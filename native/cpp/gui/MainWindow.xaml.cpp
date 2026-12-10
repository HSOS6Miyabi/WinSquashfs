// SPDX-License-Identifier: GPL-3.0-only
#include "pch.h"
#include "MainWindow.xaml.h"
#include "window_layout.hpp"
#include "creation_output.hpp"
#include "archive_file_source.hpp"
#include "remote_recovery.hpp"
#include "../unc_alias_policy.hpp"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif
#include <fstream>
#include <algorithm>
#include <charconv>
#include <iomanip>
#include <sstream>
#include <cwctype>
#include <array>
#include <climits>
#include <future>
namespace winrt::WinArchiveFSPro::implementation {
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Automation;
using namespace archivefs;
namespace fs=std::filesystem;
namespace {
hstring text(std::u16string_view s){return hstring(reinterpret_cast<const wchar_t*>(s.data()),static_cast<std::uint32_t>(s.size()));}
hstring text(std::string_view s){try{return text(to_utf16(s));}catch(...){return L"[invalid UTF-8]";}}
std::u16string display_name(ArchiveTree::NodePtr const& node){try{return to_utf16(node->name);}catch(const std::invalid_argument&){return node->windows_name;}}
std::u16string u16(hstring const& s){return {reinterpret_cast<const char16_t*>(s.c_str()),s.size()};}
StackPanel panel(bool horizontal=false){StackPanel p;p.Spacing(8);if(horizontal)p.Orientation(Orientation::Horizontal);return p;}
TextBlock label(hstring const& content,double size=14){TextBlock t;t.Text(content);t.FontSize(size);t.TextWrapping(TextWrapping::Wrap);if(size>=18)t.FontWeight(Windows::UI::Text::FontWeight{600});return t;}
Button action_button(hstring const& title,std::wstring_view id={}){
    Button b;auto caption=label(title);caption.TextAlignment(TextAlignment::Center);
    b.Content(caption);b.MinWidth(0);b.MaxWidth(240);b.MinHeight(32);b.Padding(Thickness{12,5,12,5});
    b.HorizontalAlignment(HorizontalAlignment::Left);b.VerticalAlignment(VerticalAlignment::Center);
    AutomationProperties::SetName(b,title);if(!id.empty())AutomationProperties::SetAutomationId(b,hstring(id));return b;
}
Button button(hstring const& title,std::function<void()> action,std::wstring_view id={}){
    auto b=action_button(title,id);b.Click([action=std::move(action)](auto const&,auto const&){action();});return b;
}
template<class T>void field_header(T const& field,hstring const& title){
    if(auto current=field.Header().template try_as<TextBlock>()){
        if(current.Text()==title)return;
        current.Text(title);
    }else{
        if(!title.empty())field.Header(label(title));
        else field.Header(nullptr);
    }
    AutomationProperties::SetName(field,title);
}
template<class T>void field_layout(T const& field){
    field.MinWidth(0);field.HorizontalAlignment(HorizontalAlignment::Stretch);
    field.VerticalAlignment(VerticalAlignment::Bottom);
}
TextBox box(hstring const& header,hstring const& value=L""){TextBox b;field_header(b,header);field_layout(b);b.Text(value);return b;}
CheckBox check(hstring const& title,bool enabled=false){
    CheckBox c;c.Content(label(title));c.MinWidth(0);c.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    c.VerticalAlignment(VerticalAlignment::Top);AutomationProperties::SetName(c,title);c.IsChecked(enabled);return c;
}
template<class T>T identify(T const& element,std::wstring_view id){AutomationProperties::SetAutomationId(element,hstring(id));return element;}
// Template buttons need explicit accessibility names and stable identifiers
// just like the other controls created by this window.
void identify_dialog_buttons(DependencyObject const& node,ContentDialog const& dialog,hstring const& id){
    if(auto control=node.try_as<Button>()){
        auto name=control.Name();
        hstring caption;
        if(name==L"PrimaryButton")caption=dialog.PrimaryButtonText();
        else if(name==L"SecondaryButton")caption=dialog.SecondaryButtonText();
        else if(name==L"CloseButton")caption=dialog.CloseButtonText();
        if(!caption.empty()){
            AutomationProperties::SetAutomationId(control,hstring(std::wstring(id)+std::wstring(name)));
            AutomationProperties::SetName(control,caption);
        }
    }
    auto count=Media::VisualTreeHelper::GetChildrenCount(node);
    for(int i=0;i<count;++i)identify_dialog_buttons(Media::VisualTreeHelper::GetChild(node,i),dialog,id);
}
Windows::Foundation::IAsyncOperation<ContentDialogResult> show_window_dialog(Grid root,ContentDialog dialog,hstring id){
    identify(dialog,id);
    dialog.Opened([id](ContentDialog const& sender,ContentDialogOpenedEventArgs const&){
        identify_dialog_buttons(sender,sender,id);
    });
    // The modal remains part of this window's visual and automation tree.
    // This also avoids separate popup roots on compact and mixed-DPI windows.
    Grid::SetRowSpan(dialog,static_cast<int>(root.RowDefinitions().Size()));
    root.Children().Append(dialog);
    struct RemoveDialog{
        Grid root;ContentDialog dialog;
        ~RemoveDialog(){try{uint32_t index=0;if(root.Children().IndexOf(dialog,index))root.Children().RemoveAt(index);}catch(...){}}
    } cleanup{root,dialog};
    dialog.XamlRoot(root.XamlRoot());
    co_return co_await dialog.ShowAsync(ContentDialogPlacement::InPlace);
}
void accent(Button const& control){auto resources=Application::Current().Resources();auto key=box_value(L"AccentButtonStyle");try{control.Style(resources.Lookup(key).as<Style>());}catch(const hresult_error&){}}
bool checked(CheckBox const& c){auto value=c.IsChecked();return value&&value.Value();}
ComboBox combo(hstring const& header,std::initializer_list<hstring> values,int selected=0){ComboBox c;field_header(c,header);field_layout(c);for(auto& v:values)c.Items().Append(box_value(v));c.SelectedIndex(selected);return c;}
NumberBox numeric(hstring const& title,double minimum,double maximum,double value=std::numeric_limits<double>::quiet_NaN()) {NumberBox b;field_header(b,title);field_layout(b);b.Minimum(minimum);b.Maximum(maximum);b.SmallChange(1);b.LargeChange(10);b.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Compact);b.Value(value);return b;}
IInspectable archive_list_item(hstring const& name,hstring const& detail){
    return box_value(name+L"\n"+detail);
}
void update_archive_list_item(ListViewBase const&,ContainerContentChangingEventArgs const& args){
    if(args.InRecycleQueue())return;
    auto container=args.ItemContainer();
    auto value=std::wstring(unbox_value<hstring>(args.Item()));
    const auto separator=value.rfind(L'\n');
    if(separator==std::wstring::npos)return;
    hstring name(value.substr(0,separator)),detail(value.substr(separator+1));
    auto full=name+L"  "+detail;
    AutomationProperties::SetName(container,full);ToolTipService::SetToolTip(container,box_value(full));
    if(auto row=container.ContentTemplateRoot().try_as<Grid>()){
        row.Children().GetAt(0).as<TextBlock>().Text(name);
        row.Children().GetAt(1).as<TextBlock>().Text(detail);
        args.Handled(true);
    }else if(args.Phase()==0){
        args.RegisterUpdateCallback(update_archive_list_item);
    }
}
void configure_archive_list(ListView const& list){
    auto item_template=Markup::XamlReader::Load(LR"(
        <DataTemplate xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation">
            <Grid ColumnSpacing="12" MinHeight="32" HorizontalAlignment="Stretch">
                <Grid.ColumnDefinitions>
                    <ColumnDefinition Width="*"/>
                    <ColumnDefinition Width="Auto"/>
                </Grid.ColumnDefinitions>
                <TextBlock AutomationProperties.AutomationId="ArchiveEntryName"
                    Text="{Binding}" TextWrapping="NoWrap" TextTrimming="CharacterEllipsis" VerticalAlignment="Center"/>
                <TextBlock Grid.Column="1" AutomationProperties.AutomationId="ArchiveEntryDetail"
                    FontSize="12" MaxWidth="124" TextWrapping="NoWrap" TextTrimming="CharacterEllipsis"
                    TextAlignment="Right" VerticalAlignment="Center"/>
            </Grid>
        </DataTemplate>
    )").as<DataTemplate>();
    list.ItemTemplate(item_template);
    list.ContainerContentChanging(update_archive_list_item);
}
std::optional<int> signed_number(NumberBox const& box,int minimum,int maximum){auto v=box.Value();if(std::isnan(v))return std::nullopt;if(!std::isfinite(v)||v<minimum||v>maximum||v!=std::floor(v))throw std::invalid_argument("invalid numeric setting");return static_cast<int>(v);}
unsigned number(NumberBox const& box,unsigned maximum){auto v=box.Value();if(!std::isfinite(v)||v<0||v>maximum||v!=std::floor(v))throw std::invalid_argument("invalid numeric setting");return static_cast<unsigned>(v);}
std::optional<unsigned> optional_number(NumberBox const& box,unsigned maximum){return std::isnan(box.Value())?std::nullopt:std::optional<unsigned>(number(box,maximum));}
std::string selected_text(ComboBox const& c){return to_utf8(u16(unbox_value<hstring>(c.SelectedItem())));}
std::wstring lower(std::wstring s){for(auto& c:s)c=static_cast<wchar_t>(towlower(c));return s;}
std::string format_name(ArchiveFormat f){return std::string(archive_format_name(f));}

hstring remote_protocol_title(RemoteProtocol protocol){
    switch(protocol){
    case RemoteProtocol::dav:return L"WebDAV";
    case RemoteProtocol::s3:return L"S3";
    case RemoteProtocol::ftp:return L"FTP";
    case RemoteProtocol::ftps:return L"FTPS";
    case RemoteProtocol::sftp:return L"SFTP";
    case RemoteProtocol::scp:return L"SCP";
    }
    return L"";
}
std::u16string remote_unc(const RemoteConnection& p){
    return u"\\\\"+std::u16string(archive_namespace_host(!p.read_only))+u"\\"+to_utf16(remote_protocol_name(p.protocol))+u"\\"+to_utf16(p.name);
}
// Keep the existing controls in the visual tree when the viewport changes.
// Collapsed fields do not reserve rows or columns.
void grid_columns(Grid const& grid,unsigned count,bool compact=false){
    auto children=grid.Children();unsigned visible=0;
    for(auto const& child:children)if(child.Visibility()==Visibility::Visible)++visible;
    count=std::max(1u,std::min(count,visible));
    const auto rows=(visible+count-1)/count;
    bool changed=grid.ColumnDefinitions().Size()!=count||grid.RowDefinitions().Size()!=rows;
    unsigned index=0;
    for(auto const& child:children){
        if(child.Visibility()==Visibility::Collapsed)continue;
        auto element=child.as<FrameworkElement>();
        if(Grid::GetColumn(element)!=static_cast<int>(index%count)||Grid::GetRow(element)!=static_cast<int>(index/count))changed=true;
        ++index;
    }
    if(!changed)return;
    grid.ColumnDefinitions().Clear();grid.RowDefinitions().Clear();
    for(unsigned i=0;i<count;++i){
        ColumnDefinition column;column.Width(GridLength{1,compact?GridUnitType::Auto:GridUnitType::Star});
        grid.ColumnDefinitions().Append(column);
    }
    for(unsigned i=0;i<rows;++i){
        RowDefinition row;row.Height(GridLength{1,GridUnitType::Auto});grid.RowDefinitions().Append(row);
    }
    index=0;
    for(auto const& child:children){
        const bool visible_child=child.Visibility()==Visibility::Visible;
        auto element=child.as<FrameworkElement>();
        Grid::SetColumn(element,visible_child?static_cast<int>(index%count):0);
        Grid::SetRow(element,visible_child?static_cast<int>(index/count):0);
        if(visible_child)++index;
    }
}
unsigned fitting_columns(double width,unsigned maximum,double cell_width,double spacing){
    return static_cast<unsigned>(std::clamp(std::floor((width+spacing)/(cell_width+spacing)),1.0,static_cast<double>(maximum)));
}
Grid responsive_grid(std::vector<UIElement> const& elements,unsigned maximum,double cell_width){
    Grid grid;grid.ColumnSpacing(12);grid.RowSpacing(8);
    for(auto const& element:elements){
        if(auto field=element.try_as<FrameworkElement>()){
            field.HorizontalAlignment(HorizontalAlignment::Stretch);
            if(field.try_as<Grid>())field.VerticalAlignment(VerticalAlignment::Top);
        }
        grid.Children().Append(element);
    }
    auto reflow=[maximum,cell_width](Grid const& g,double width){
        grid_columns(g,width>0?fitting_columns(width,maximum,cell_width,12):1);
    };
    grid_columns(grid,1);
    grid.SizeChanged([reflow](IInspectable const& sender,SizeChangedEventArgs const& args){
        reflow(sender.as<Grid>(),args.NewSize().Width);
    });
    auto weak=make_weak(grid);
    for(auto const& element:elements)element.RegisterPropertyChangedCallback(UIElement::VisibilityProperty(),
        [weak,reflow](DependencyObject const&,DependencyProperty const&){
            if(auto g=weak.get())reflow(g,g.ActualWidth());
        });
    return grid;
}
// Use the natural caption widths, including button padding. A group shares
// columns only when every row fits; short localized commands stay on one row.
Grid command_grid(std::vector<UIElement> const& elements,unsigned maximum,double button_width){
    Grid grid;grid.ColumnSpacing(8);grid.RowSpacing(8);
    std::vector<double> preferred;
    for(auto const& element:elements){
        auto control=element.as<Button>();
        auto caption=control.Content().as<TextBlock>();
        auto measurement=label(caption.Text());measurement.TextWrapping(TextWrapping::NoWrap);
        measurement.Measure(Windows::Foundation::Size{10000,1000});
        const auto width=std::clamp(std::ceil(static_cast<double>(measurement.DesiredSize().Width))+32.0,44.0,button_width);
        preferred.push_back(width);control.MaxWidth(width);
        control.HorizontalAlignment(HorizontalAlignment::Left);control.VerticalAlignment(VerticalAlignment::Stretch);
        grid.Children().Append(control);
    }
    auto reflow=[maximum,preferred=std::move(preferred)](Grid const& g,double width){
        if(width<=0)return;
        std::vector<double> visible;
        const auto children=g.Children();
        for(unsigned i=0;i<children.Size();++i){
            auto control=children.GetAt(i).as<FrameworkElement>();
            const auto limit=std::min(width,preferred.at(i));
            if(control.MaxWidth()!=limit)control.MaxWidth(limit);
            if(control.Visibility()==Visibility::Visible)visible.push_back(limit);
        }
        auto columns=std::max(1u,std::min(maximum,static_cast<unsigned>(visible.size())));
        for(;columns>1;--columns){
            std::vector<double> widths(columns,0.0);
            for(unsigned i=0;i<visible.size();++i)widths[i%columns]=std::max(widths[i%columns],visible[i]);
            double required=(columns-1)*8.0;
            for(auto w:widths)required+=w;
            if(required<=width)break;
        }
        grid_columns(g,columns,true);
    };
    grid_columns(grid,1,true);
    grid.SizeChanged([reflow](IInspectable const& sender,SizeChangedEventArgs const& args){
        reflow(sender.as<Grid>(),args.NewSize().Width);
    });
    auto weak=make_weak(grid);
    for(auto const& element:elements)element.RegisterPropertyChangedCallback(UIElement::VisibilityProperty(),
        [weak,reflow](DependencyObject const&,DependencyProperty const&){
            if(auto g=weak.get()){
                if(g.ActualWidth()>0)reflow(g,g.ActualWidth());
                else grid_columns(g,1,true);
            }
        });
    return grid;
}
// Pair a text field with its action. The field takes the remaining width;
// narrow cards place the action on a separate row.
Grid field_action_row(FrameworkElement const& field,FrameworkElement const& action,
    bool leading=false,double minimum=300,double field_width=0){
    Grid grid;grid.ColumnSpacing(8);grid.RowSpacing(8);
    field.HorizontalAlignment(HorizontalAlignment::Stretch);
    action.HorizontalAlignment(action.try_as<Grid>()?HorizontalAlignment::Stretch:HorizontalAlignment::Left);
    action.VerticalAlignment(VerticalAlignment::Bottom);
    grid.Children().Append(field);grid.Children().Append(action);
    auto place=[leading,field_width](Grid const& g,bool wide){
        const auto cols=wide?2u:1u;
        if(g.ColumnDefinitions().Size()==cols)return;
        g.ColumnDefinitions().Clear();g.RowDefinitions().Clear();
        auto field=g.Children().GetAt(0).as<FrameworkElement>();auto action=g.Children().GetAt(1).as<FrameworkElement>();const bool action_group=static_cast<bool>(action.try_as<Grid>());
        if(wide){
            for(unsigned i=0;i<2;++i){
                ColumnDefinition col;const bool is_field=i==(leading?1u:0u);
                col.Width(is_field?(field_width>0?GridLength{field_width,GridUnitType::Pixel}:GridLength{1,GridUnitType::Star}):
                    (field_width>0&&action_group?GridLength{1,GridUnitType::Star}:GridLength{1,GridUnitType::Auto}));
                g.ColumnDefinitions().Append(col);
            }
            Grid::SetColumn(field,leading?1:0);Grid::SetColumn(action,leading?0:1);
            Grid::SetRow(field,0);Grid::SetRow(action,0);
        }else{
            ColumnDefinition col;col.Width(GridLength{1,GridUnitType::Star});g.ColumnDefinitions().Append(col);
            Grid::SetColumn(field,0);Grid::SetColumn(action,0);
            Grid::SetRow(field,0);Grid::SetRow(action,1);
        }
        for(unsigned i=0;i<(wide?1u:2u);++i){
            RowDefinition row;row.Height(GridLength{1,GridUnitType::Auto});g.RowDefinitions().Append(row);
        }
    };
    place(grid,false);
    grid.SizeChanged([place,minimum](IInspectable const& sender,SizeChangedEventArgs const& args){
        place(sender.as<Grid>(),args.NewSize().Width>=minimum);
    });
    return grid;
}
// Page columns use the actual content viewport, independently of child desired sizes.
Grid split_page(UIElement const& primary,UIElement const& secondary,double minimum=600,double primary_weight=0.85){
    Grid grid;grid.ColumnSpacing(12);grid.RowSpacing(12);
    for(auto const& element:{primary,secondary}){
        auto child=element.as<FrameworkElement>();child.HorizontalAlignment(HorizontalAlignment::Stretch);
        child.VerticalAlignment(VerticalAlignment::Top);grid.Children().Append(child);
    }
    grid_columns(grid,1);
    grid.SizeChanged([minimum,primary_weight](IInspectable const& sender,SizeChangedEventArgs const& args){
        auto g=sender.as<Grid>();unsigned columns=args.NewSize().Width>=minimum?2:1;
        if(g.ColumnDefinitions().Size()==columns)return;
        grid_columns(g,columns);
        if(columns==2){
            g.ColumnDefinitions().GetAt(0).Width(GridLength{primary_weight,GridUnitType::Star});
            g.ColumnDefinitions().GetAt(1).Width(GridLength{2.0-primary_weight,GridUnitType::Star});
        }
    });
    return grid;
}
Grid remote_grid(std::initializer_list<UIElement> elements,unsigned maximum=2,double cell_width=220){
    return responsive_grid(std::vector<UIElement>(elements),maximum,cell_width);
}
Border remote_card(UIElement const& content){
    Border card;
    try{
        card=Markup::XamlReader::Load(LR"(<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Background="{ThemeResource CardBackgroundFillColorDefaultBrush}" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" BorderThickness="1" CornerRadius="8"/>)").as<Border>();
    }catch(const hresult_error&){}
    card.Padding(Thickness{16,16,16,16});card.HorizontalAlignment(HorizontalAlignment::Stretch);card.Child(content);
    return card;
}
std::string normalized_remote_root(std::string root,bool prefix){
    if(root.empty())return "/";
    if(prefix&&root.front()!='/')root.insert(root.begin(),'/');
    while(root.size()>1&&root.back()=='/')root.pop_back();
    return root;
}
std::exception_ptr save_and_restart_settings(const Settings& settings){
    const bool running=agent_running();
    settings.save();
    if(running){
        try{stop_agent();start_agent();}
        catch(...){return std::current_exception();}
    }
    return {};
}
bool remote_has_pending_cache(const RemoteConnection& connection){
    auto dir=settings_directory()/L"remote-cache"/fs::path(to_utf16(remote_protocol_name(connection.protocol)))/fs::path(to_utf16(connection.name));
    if(!fs::exists(dir))return false;
    for(const auto& item:fs::directory_iterator(dir)){
        if(!item.is_directory()||!item.path().filename().wstring().starts_with(L"pending-"))continue;
        try{if(read_remote_recovery(item.path()).phase!="committed")return true;}
        catch(...){return true;}
    }
    return false;
}

struct PasswordDialogState {bool checking=false;std::stop_source stop;};
fire_and_forget validate_password_dialog(ContentDialog dialog,ContentDialogButtonClickEventArgs args,
    PasswordBox input,CheckBox remember,TextBlock message,ProgressRing progress,
    std::shared_ptr<PasswordDialogState> state,fs::path path,bool chinese){
    auto deferral=args.GetDeferral();
    try{
        if(state->checking||input.Password().empty()){args.Cancel(true);deferral.Complete();co_return;}
        auto password=std::make_shared<ArchivePassword>(to_utf8(u16(input.Password())));
        const bool persist=checked(remember);
        state->checking=true;state->stop=std::stop_source();
        auto token=state->stop.get_token();
        input.Password(L"");input.IsEnabled(false);remember.IsEnabled(false);
        dialog.IsPrimaryButtonEnabled(false);progress.IsActive(true);progress.Visibility(Visibility::Visible);
        message.Text(chinese?L"正在校验密码…":L"Checking password…");
        apartment_context ui;
        std::exception_ptr error;
        co_await resume_background();
        try{
            auto opener=make_archive_source_opener(application_directory());
            auto tree=opener(open_archive_path_source(path,opener,SourcePolicy::transient_handle,password));
            if(!tree->check_password(token))throw std::invalid_argument("Archive contains no encrypted members");
            tree->validate_path();
            if(token.stop_requested())throw std::runtime_error("operation cancelled");
            save_archive_password(path,*password,persist);
        }catch(...){error=std::current_exception();}
        co_await ui;
        state->checking=false;progress.IsActive(false);progress.Visibility(Visibility::Collapsed);
        input.IsEnabled(true);remember.IsEnabled(true);
        if(error){
            args.Cancel(true);
            if(token.stop_requested())message.Text(chinese?L"已取消密码校验。":L"Password check cancelled.");
            else try{std::rethrow_exception(error);}
            catch(const ArchivePasswordError&){message.Text(chinese?L"密码错误或加密数据已损坏，请重新输入。":L"Incorrect password or damaged encrypted data. Try again.");}
            catch(const std::invalid_argument& e){message.Text(text(e.what()));}
            catch(const std::exception& e){message.Text(text(e.what()));}
            catch(...){message.Text(chinese?L"无法校验密码。":L"Could not validate password.");}
            input.Focus(FocusState::Programmatic);
        }
    }catch(...){
        try{args.Cancel(true);state->checking=false;progress.IsActive(false);progress.Visibility(Visibility::Collapsed);
            input.IsEnabled(true);remember.IsEnabled(true);dialog.IsPrimaryButtonEnabled(!input.Password().empty());
            message.Text(chinese?L"无法校验密码。":L"Could not validate password.");}catch(...){}
    }
    try{deferral.Complete();}catch(...){}
}
}
MainWindow::MainWindow(){
    InitializeComponent();try{settings_=Settings::load();}catch(...){settings_.root=fs::temp_directory_path();}
    chinese_=settings_.language=="zh-CN"||(settings_.language=="system"&&PRIMARYLANGID(GetUserDefaultUILanguage())==LANG_CHINESE);
    Title(L"WinArchiveFSPro");
    try{SystemBackdrop(Microsoft::UI::Xaml::Media::MicaBackdrop());}catch(const hresult_error&){}
    // The window rectangle is in physical pixels, while the layout uses DIPs.
    // Keep the entire initial rectangle inside the work area of its monitor.
    const auto handle=hwnd();
    MONITORINFO monitor{};monitor.cbSize=sizeof(monitor);
    if(GetMonitorInfoW(MonitorFromWindow(handle,MONITOR_DEFAULTTONEAREST),&monitor)){
        const auto dpi=GetDpiForWindow(handle);
        const auto& work=monitor.rcWork;
        const int available_width=work.right-work.left,available_height=work.bottom-work.top;
        if(available_width>0&&available_height>0){
            const int width=window_layout::initial_width(available_width,dpi);
            const int height=window_layout::initial_height(available_height,dpi);
            SetWindowPos(handle,nullptr,work.left+(available_width-width)/2,
                work.top+(available_height-height)/2,width,height,SWP_NOZORDER|SWP_NOACTIVATE);
        }
    }
    try{
        AppWindow().SetIcon(text((application_directory()/L"Assets"/L"app-icon.ico").u16string()));
    }catch(const hresult_error&){}
    auto root=LayoutRoot();root.Language(chinese_?L"zh-CN":L"en-US");root.RequestedTheme(settings_.theme=="dark"?ElementTheme::Dark:settings_.theme=="light"?ElementTheme::Light:ElementTheme::Default);root.Padding(Thickness{8,8,8,8});for(int i=0;i<2;++i){RowDefinition row;row.Height(i==0?GridLength{1,GridUnitType::Star}:GridLength{1,GridUnitType::Auto});root.RowDefinitions().Append(row);}
    nav_host_=NavigationView();nav_host_.PaneDisplayMode(NavigationViewPaneDisplayMode::Auto);nav_host_.IsBackButtonVisible(NavigationViewBackButtonVisible::Collapsed);nav_host_.IsSettingsVisible(false);nav_host_.OpenPaneLength(208);nav_host_.CompactModeThresholdWidth(480);nav_host_.ExpandedModeThresholdWidth(window_layout::expanded_navigation_width_dip);
    const std::array<hstring,7> titles{tr(L"Browse",L"浏览"),tr(L"Create",L"创建"),tr(L"Mounted archives",L"挂载管理"),tr(L"UNC access",L"UNC 访问"),tr(L"Settings and about",L"设置与关于"),tr(L"Devices",L"设备管理"),tr(L"Remote connections",L"远程连接")};
    const std::array<hstring,7> ids{L"NavBrowse",L"NavPack",L"NavMount",L"NavUnc",L"NavTools",L"NavDevices",L"NavRemote"};
    const std::array<Symbol,7> icons{Symbol::Folder,Symbol::Add,Symbol::Folder,Symbol::Link,Symbol::Setting,Symbol::Phone,Symbol::World};
    for(int i:{0,1,2,3,5,6,4}){NavigationViewItem item;item.Content(box_value(titles[i]));item.Icon(SymbolIcon(icons[i]));item.Tag(box_value(i));identify(item,ids[i]);nav_items_[i]=item;nav_host_.MenuItems().Append(item);}
    nav_host_.SelectionChanged([this](auto const&,NavigationViewSelectionChangedEventArgs const& args){if(auto item=args.SelectedItem().try_as<NavigationViewItem>()){auto page=unbox_value<int>(item.Tag());if(page!=page_)navigate(page);}});
    Grid content;RowDefinition area;area.Height(GridLength{1,GridUnitType::Star});content.RowDefinitions().Append(area);RowDefinition actions;actions.Height(GridLength{1,GridUnitType::Auto});content.RowDefinitions().Append(actions);
    scroll_=ScrollViewer();scroll_.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);scroll_.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);scroll_.HorizontalScrollMode(ScrollMode::Disabled);scroll_.HorizontalContentAlignment(HorizontalAlignment::Stretch);identify(scroll_,L"PageScroll");body_=panel();body_.HorizontalAlignment(HorizontalAlignment::Left);body_.Width(0);body_.MaxWidth(1600);body_.Spacing(12);body_.DragOver([this](auto const&,DragEventArgs const& args){if(!busy_&&(page_==0||page_==1)&&args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))args.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);});body_.Drop([this](auto const&,DragEventArgs const& args){if(page_==0||page_==1)accept_drop(args,page_==1);});body_.Margin(Thickness{16,12,16,12});scroll_.Content(body_);content.Children().Append(scroll_);
    scroll_.SizeChanged([this](auto const&,auto const&){if(browser_resize_)browser_resize_();});
    page_actions_=panel();page_actions_.HorizontalAlignment(HorizontalAlignment::Left);page_actions_.Width(0);page_actions_.MaxWidth(1600);page_actions_.Margin(Thickness{16,8,16,8});
    page_actions_host_=ContentControl();page_actions_host_.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    page_actions_host_.Content(page_actions_);Grid::SetRow(page_actions_host_,1);content.Children().Append(page_actions_host_);
    // Constrain both panels to the NavigationView content area, including room for
    // a vertical scrollbar. A child grid must never enlarge the scroll extent.
    content.SizeChanged([this](IInspectable const&,SizeChangedEventArgs const& args){
        auto width=std::clamp(static_cast<double>(args.NewSize().Width)-52.0,0.0,1600.0);
        body_.Width(width);page_actions_.Width(width);
        if(browser_resize_)browser_resize_();
    });
    nav_host_.Content(content);Grid::SetRow(nav_host_,0);root.Children().Append(nav_host_);
    Grid footer;footer.ColumnSpacing(8);footer.Padding(Thickness{8,4,8,4});footer.MinHeight(32);
    for(auto unit:{GridUnitType::Auto,GridUnitType::Auto,GridUnitType::Star}){
        ColumnDefinition column;column.Width(GridLength{1,unit});footer.ColumnDefinitions().Append(column);
    }
    progress_=ProgressRing();progress_.Width(20);progress_.Height(20);progress_.IsActive(false);
    progress_.Visibility(Visibility::Collapsed);progress_.VerticalAlignment(VerticalAlignment::Center);footer.Children().Append(progress_);
    cancel_=button(tr(L"Cancel operation",L"取消操作"),[this]{stop_.request_stop();},L"OperationCancel");
    cancel_.IsEnabled(false);cancel_.Visibility(Visibility::Collapsed);Grid::SetColumn(cancel_,1);footer.Children().Append(cancel_);
    status_=identify(label(tr(L"Ready",L"就绪"),12),L"StatusText");status_.VerticalAlignment(VerticalAlignment::Center);
    status_.MaxLines(2);status_.TextTrimming(TextTrimming::CharacterEllipsis);
    status_.RegisterPropertyChangedCallback(TextBlock::TextProperty(),[](DependencyObject const& sender,DependencyProperty const&){auto value=sender.as<TextBlock>();ToolTipService::SetToolTip(value,box_value(value.Text()));});
    Grid::SetColumn(status_,2);footer.Children().Append(status_);Grid::SetRow(footer,1);root.Children().Append(footer);
    mount_timer_=DispatcherQueue().CreateTimer();mount_timer_.Interval(std::chrono::seconds(1));mount_timer_.Tick([this](auto const&,auto const&){
        if(busy_||closing_)return;
        const auto count=mounts_.size();
        std::erase_if(mounts_,[](auto& m){return !m->mounted();});
        if(count!=mounts_.size()){refresh_mounts();refresh_drive_choices();}
        check_source();
    });mount_timer_.Start();
    AppWindow().Closing([this](auto const&,Microsoft::UI::Windowing::AppWindowClosingEventArgs const& args){
        if(remote_confirmation_open_||(busy_&&!cancel_.IsEnabled())){args.Cancel(true);return;}
        if(!busy_&&page_==6&&remote_dirty_&&remote_dirty_()){args.Cancel(true);confirm_remote_leave(-1);}
    });
    Closed([this](auto const&,auto const&){closing_=true;remote_dirty_={};stop_.request_stop();if(cancel_password_dialog_)cancel_password_dialog_();preview_stop_.request_stop();device_stop_.request_stop();mount_timer_.Stop();mounts_.clear();});
    navigate(0);
}
HWND MainWindow::hwnd(){HWND result=nullptr;check_hresult(get_strong().as<Microsoft::UI::Xaml::Window>().as<IWindowNative>()->get_WindowHandle(&result));return result;}
fire_and_forget MainWindow::check_source(){
    if(closing_||source_check_pending_||busy_||!archive_||!archive_->source_changed())co_return;
    auto lifetime=get_strong();
    auto tree=archive_;
    source_check_pending_=true;
    apartment_context ui;
    bool invalid=false;
    co_await resume_background();
    try{tree->validate_path();}catch(...){invalid=true;}
    try{co_await ui;}catch(...){co_return;}
    source_check_pending_=false;
    if(closing_||busy_||archive_!=tree||!invalid)co_return;
    archive_.reset();directory_.reset();image_.clear();
    ++preview_revision_;preview_stop_.request_stop();
    if(page_==0)refresh_entries();
    status_.Text(tr(L"Source archive removed or modified",L"源存档已删除或修改"));
}
void MainWindow::report(std::exception_ptr error){try{if(error)std::rethrow_exception(error);}catch(const hresult_error& e){status_.Text(e.message());}catch(const std::exception& e){status_.Text(text(e.what()));}catch(...){status_.Text(tr(L"Operation failed",L"操作失败"));}}
fire_and_forget MainWindow::run(Task task,hstring message,std::function<void(std::exception_ptr)> on_error,bool cancellable){auto lifetime=get_strong();if(busy_||closing_)co_return;busy_=true;stop_=std::stop_source();auto token=stop_.get_token();nav_host_.IsEnabled(false);scroll_.IsEnabled(false);page_actions_host_.IsEnabled(false);progress_.Visibility(Visibility::Visible);progress_.IsActive(true);cancel_.IsEnabled(cancellable);cancel_.Visibility(cancellable?Visibility::Visible:Visibility::Collapsed);status_.Text(message);apartment_context ui;std::exception_ptr error;std::function<void()> finish;
    co_await resume_background();try{finish=task(token);}catch(...){error=std::current_exception();}try{co_await ui;}catch(...){co_return;}if(closing_)co_return;busy_=false;nav_host_.IsEnabled(true);scroll_.IsEnabled(true);page_actions_host_.IsEnabled(true);progress_.IsActive(false);progress_.Visibility(Visibility::Collapsed);cancel_.IsEnabled(false);cancel_.Visibility(Visibility::Collapsed);if(error){if(on_error&&!token.stop_requested()){try{on_error(error);}catch(...){report(std::current_exception());}}else report(error);co_return;}status_.Text(tr(L"Completed",L"已完成"));try{if(finish)finish();}catch(...){report(std::current_exception());}}
std::vector<fs::path> MainWindow::pick(bool folder,bool multi,bool save,bool archives){com_ptr<IFileDialog> dialog;if(save){auto value=create_instance<IFileSaveDialog>(CLSID_FileSaveDialog);dialog=value.as<IFileDialog>();}else dialog=create_instance<IFileOpenDialog>(CLSID_FileOpenDialog).as<IFileDialog>();DWORD flags=0;check_hresult(dialog->GetOptions(&flags));check_hresult(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|(folder?FOS_PICKFOLDERS:0)|(multi?FOS_ALLOWMULTISELECT:0)));if(archives&&!folder&&!save){auto supported=tr(L"Supported archives and images",L"支持的存档和镜像");auto all=tr(L"All files",L"所有文件");COMDLG_FILTERSPEC types[]={{supported.c_str(),L"*.squashfs;*.sqfs;*.sfs;*.dwarfs;*.erofs;*.zip;*.zipx;*.7z;*.rar;*.tar;*.tgz;*.tbz;*.tbz2;*.txz;*.tzst;*.tlz;*.gz;*.bz2;*.xz;*.zst;*.lz4;*.lz;*.lzma;*.z;*.cpio;*.cab;*.iso;*.udf;*.ar;*.deb;*.lha;*.lzh;*.001"},{all.c_str(),L"*.*"}};check_hresult(dialog->SetFileTypes(2,types));}auto hr=dialog->Show(hwnd());if(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED))return {};check_hresult(hr);std::vector<fs::path> result;auto append=[&](IShellItem* item){PWSTR p=nullptr;check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH,&p));result.emplace_back(p);CoTaskMemFree(p);};if(multi){auto open=dialog.as<IFileOpenDialog>();com_ptr<IShellItemArray> items;check_hresult(open->GetResults(items.put()));DWORD n=0;check_hresult(items->GetCount(&n));for(DWORD i=0;i<n;++i){com_ptr<IShellItem> item;check_hresult(items->GetItemAt(i,item.put()));append(item.get());}}else{com_ptr<IShellItem> item;check_hresult(dialog->GetResult(item.put()));append(item.get());}return result;}
void MainWindow::navigate(int page){
    if(busy_||closing_||remote_confirmation_open_||page<0||page>6)return;
    if(page_==6&&remote_dirty_&&remote_dirty_()){
        confirm_remote_leave(page);return;
    }
    remote_dirty_={};page_=page;++page_revision_;++preview_revision_;preview_stop_.request_stop();device_stop_.request_stop();
    if(nav_host_.SelectedItem()!=nav_items_[page])nav_host_.SelectedItem(nav_items_[page]);
    pack_sources_changed_={};browser_resize_={};drive_choice_=nullptr;body_.Children().Clear();page_actions_.Children().Clear();page_actions_.Orientation(Orientation::Vertical);
    body_.AllowDrop(false);scroll_.ChangeView(nullptr,0.0,nullptr,true);
    try{switch(page){case 0:browser();break;case 1:creator();break;case 2:mount_page();break;case 3:unc_page();break;case 4:about_page();break;case 5:device_page();break;default:remote_page();}}
    catch(...){report(std::current_exception());}
    page_actions_host_.Visibility(page_actions_.Children().Size()?Visibility::Visible:Visibility::Collapsed);
}
void MainWindow::browser(){
    auto header=panel();header.Spacing(8);auto children=header.Children();
    children.Append(label(tr(L"Archive browser",L"存档浏览器"),24));
    image_summary_=identify(label(L""),L"ImageSummary");image_summary_.MaxLines(2);image_summary_.TextTrimming(TextTrimming::CharacterEllipsis);children.Append(image_summary_);

    up_button_=button(L"↑",[this]{if(directory_)if(auto p=directory_->parent.lock()){directory_=p;refresh_entries();}},L"UpDirectory");
    AutomationProperties::SetName(up_button_,tr(L"Up one level",L"上一级"));
    ToolTipService::SetToolTip(up_button_,box_value(tr(L"Up one level",L"上一级")));
    address_=identify(box(tr(L"Archive path",L"存档内路径")),L"ArchivePath");
    address_.KeyDown([this](auto const&,Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e){
        if(e.Key()==Windows::System::VirtualKey::Enter&&archive_){
            try{
                auto node=archive_->find(u16(address_.Text()));if(node)node=archive_->resolve_link(node);
                if(!node||node->info.kind!=FileKind::directory)throw std::runtime_error("directory not found");
                directory_=node;refresh_entries();
            }catch(...){report(std::current_exception());}
        }
    });
    auto path_row=field_action_row(address_,up_button_,true,240);
    filter_=identify(box(tr(L"Search",L"搜索")),L"FileFilter");
    filter_.PlaceholderText(tr(L"Filter this folder; press Enter to search subfolders",L"筛选当前文件夹；按 Enter 搜索子目录"));
    filter_.TextChanged([this](auto const&,auto const&){if(!busy_){status_.Text(tr(L"Ready",L"就绪"));refresh_entries();}});
    filter_.KeyDown([this](auto const&,Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e){
        if(e.Key()==Windows::System::VirtualKey::Enter&&archive_&&!filter_.Text().empty())search_subtree();
    });
    children.Append(remote_grid({path_row,filter_},2,282));
    body_.Children().Append(header);

    entries_=identify(ListView(),L"FileList");configure_archive_list(entries_);entries_.MinHeight(0);
    entries_.VerticalAlignment(VerticalAlignment::Stretch);
    entries_.HorizontalContentAlignment(HorizontalAlignment::Stretch);ScrollViewer::SetHorizontalScrollBarVisibility(entries_,ScrollBarVisibility::Disabled);
    entries_.SelectionMode(ListViewSelectionMode::Single);
    entries_.SelectionChanged([this](auto const&,auto const&){if(!busy_){update_browser_buttons();preview_selected();}});
    auto open_selected=[this]{
        try{
            auto i=entries_.SelectedIndex();
            if(i<0||static_cast<size_t>(i)>=visible_.size()||!archive_)return;
            auto node=archive_->resolve_link(visible_[i]);
            if(node&&node->info.kind==FileKind::directory){directory_=node;refresh_entries();}
        }catch(...){report(std::current_exception());}
    };
    entries_.DoubleTapped([open_selected](auto const&,auto const&){open_selected();});
    entries_.RightTapped([this](auto const&,Microsoft::UI::Xaml::Input::RightTappedRoutedEventArgs const& e){
        auto source=e.OriginalSource().try_as<DependencyObject>();
        auto root=entries_.as<DependencyObject>();
        while(source&&source!=root){
            if(auto item=source.try_as<ListViewItem>()){item.IsSelected(true);break;}
            source=Media::VisualTreeHelper::GetParent(source);
        }
    });

    Grid files;files.RowSpacing(6);
    for(auto unit:{GridUnitType::Auto,GridUnitType::Auto,GridUnitType::Star}){
        RowDefinition row;row.Height(GridLength{1,unit});files.RowDefinitions().Append(row);
    }
    files.Children().Append(identify(label(tr(L"Files",L"文件列表"),18),L"BrowserFilesHeading"));
    Grid list_header;list_header.ColumnSpacing(12);list_header.Margin(Thickness{12,0,12,0});
    ColumnDefinition name_column;name_column.Width(GridLength{1,GridUnitType::Star});list_header.ColumnDefinitions().Append(name_column);
    ColumnDefinition detail_column;detail_column.Width(GridLength{1,GridUnitType::Auto});list_header.ColumnDefinitions().Append(detail_column);
    auto name_heading=identify(label(tr(L"Name",L"名称"),12),L"BrowserNameHeading");list_header.Children().Append(name_heading);
    auto detail_heading=identify(label(tr(L"Type / size",L"类型 / 大小"),12),L"BrowserDetailHeading");
    detail_heading.MaxWidth(124);detail_heading.TextAlignment(TextAlignment::Right);Grid::SetColumn(detail_heading,1);list_header.Children().Append(detail_heading);
    Grid::SetRow(list_header,1);files.Children().Append(list_header);
    Grid::SetRow(entries_,2);files.Children().Append(entries_);

    Grid preview_card;preview_card.RowSpacing(6);
    for(auto unit:{GridUnitType::Auto,GridUnitType::Star}){
        RowDefinition row;row.Height(GridLength{1,unit});preview_card.RowDefinitions().Append(row);
    }
    preview_card.Children().Append(identify(label(tr(L"Preview and properties",L"预览与属性"),18),L"BrowserPreviewHeading"));
    preview_=identify(TextBox(),L"FilePreview");AutomationProperties::SetName(preview_,tr(L"Preview and properties",L"预览与属性"));
    preview_.PlaceholderText(tr(L"Select a file to view its properties or preview.",L"选择文件后查看属性或预览。"));
    preview_.AcceptsReturn(true);preview_.IsReadOnly(true);preview_.TextWrapping(TextWrapping::Wrap);preview_.MinHeight(0);
    preview_.VerticalAlignment(VerticalAlignment::Stretch);
    ScrollViewer::SetVerticalScrollBarVisibility(preview_,ScrollBarVisibility::Auto);
    Grid::SetRow(preview_,1);preview_card.Children().Append(preview_);

    auto files_border=remote_card(files),preview_border=remote_card(preview_card);
    files_border.Height(290);preview_border.Height(290);
    auto browser_split=split_page(files_border,preview_border,600,1.15);
    identify(browser_split,L"BrowserContentSplit");body_.Children().Append(browser_split);

    MenuFlyout menu;
    auto item=[&menu](hstring title,std::function<void()> action,std::wstring_view id){
        MenuFlyoutItem value;value.Text(title);identify(value,id);
        value.Click([action=std::move(action)](auto const&,auto const&){action();});
        menu.Items().Append(value);return value;
    };
    auto open_archive=item(tr(L"Open archive…",L"打开存档…"),[this]{try{auto p=pick(false,false,false,true);if(!p.empty())open_image(p.front());}catch(...){report(std::current_exception());}},L"BrowserOpenArchive");

    MenuFlyoutSubItem recent;recent.Text(tr(L"Recent archives",L"最近打开"));identify(recent,L"BrowserRecent");
    for(auto& p:recent_images()){MenuFlyoutItem entry;entry.Text(text(p.u16string()));entry.Click([this,p](auto const&,auto const&){open_image(p);});recent.Items().Append(entry);}
    if(recent.Items().Size()){MenuFlyoutSeparator separator;recent.Items().Append(separator);}
    MenuFlyoutItem clear_recent;clear_recent.Text(tr(L"Clear history",L"清除历史记录"));identify(clear_recent,L"BrowserClearRecent");
    clear_recent.Click([this](auto const&,auto const&){try{clear_recent_images();navigate(0);}catch(...){report(std::current_exception());}});
    recent.Items().Append(clear_recent);menu.Items().Append(recent);

    auto batch=item(tr(L"Batch extract…",L"批量提取…"),[this]{try{
        auto images=pick(false,true,false,true);if(images.empty())return;auto destination=pick(true);if(destination.empty())return;
        extract_batch_gui(std::make_shared<BatchExtraction>(BatchExtraction{std::move(images),destination.front(),{},0}));
    }catch(...){report(std::current_exception());}},L"BrowserBatchExtract");
    MenuFlyoutSeparator separator1;menu.Items().Append(separator1);

    auto open_folder=item(tr(L"Open folder",L"打开文件夹"),open_selected,L"BrowserOpenFolder");
    auto extract_selected=item(tr(L"Extract selected…",L"提取选中项…"),[this]{extract(false);},L"BrowserExtractSelected");
    auto extract_all=item(tr(L"Extract all…",L"全部提取…"),[this]{extract(true);},L"BrowserExtractAll");
    auto search_subfolders=item(tr(L"Search subfolders",L"搜索子目录"),[this]{search_subtree();},L"BrowserSearchSubfolders");
    MenuFlyoutSeparator separator2;menu.Items().Append(separator2);

    auto mount_auto=item(tr(L"Mount archive",L"挂载存档"),[this]{if(!image_.empty())mount_path(image_,{});},L"BrowserMount");
    MenuFlyoutSubItem mount_drive;mount_drive.Text(tr(L"Mount to drive",L"挂载到盘符"));identify(mount_drive,L"BrowserMountDriveMenu");menu.Items().Append(mount_drive);
    auto verify=item(tr(L"Verify archive",L"校验存档"),[this]{
        if(!archive_)return;auto tree=archive_;
        run([this,tree](std::stop_token s){auto r=tree->verify(s);return [this,r]{
            status_.Text(text(std::to_string(r.files))+tr(L" files / ",L" 个文件 / ")+text(std::to_string(r.bytes))+tr(L" bytes",L" 字节"));
        };},tr(L"Verifying",L"正在校验"));
    },L"BrowserVerify");
    auto open_unc=item(tr(L"Open UNC",L"打开 UNC"),[this]{if(!image_.empty())open_image(image_,4);},L"BrowserOpenUnc");
    auto copy_unc=item(tr(L"Copy UNC path",L"复制 UNC 路径"),[this]{try{
        if(image_.empty())return;Windows::ApplicationModel::DataTransfer::DataPackage data;
        data.SetText(text(Settings::load().unc_path(image_)));Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(data);
        status_.Text(tr(L"UNC path copied",L"已复制 UNC 路径"));
    }catch(...){report(std::current_exception());}},L"BrowserCopyUnc");
    MenuFlyoutSeparator separator3;menu.Items().Append(separator3);

    auto unlock=item(tr(L"Unlock an archive…",L"解锁存档…"),[this]{unlock_archive();},L"BrowserUnlock");
    auto forget=item(tr(L"Forget saved password…",L"删除已保存的密码…"),[this]{try{
        auto p=pick(false,false,false,true);if(!p.empty()){forget_archive_password(p.front());status_.Text(tr(L"Password removed",L"已删除密码"));}
    }catch(...){report(std::current_exception());}},L"BrowserForgetPassword");
    auto close=item(tr(L"Close archive",L"关闭存档"),[this]{archive_.reset();directory_.reset();image_.clear();refresh_entries();},L"BrowserClose");

    menu.Opening([this,open_folder,extract_selected,extract_all,search_subfolders,mount_auto,mount_drive,verify,open_unc,copy_unc,close](auto const&,auto const&){
        const bool opened=static_cast<bool>(archive_);
        const auto index=entries_?entries_.SelectedIndex():-1;
        const bool selected=index>=0&&static_cast<std::size_t>(index)<visible_.size();
        bool directory=false;
        if(selected&&archive_)try{auto node=archive_->resolve_link(visible_[index]);directory=node&&node->info.kind==FileKind::directory;}catch(...){}
        const bool extractable=selected&&(visible_[index]->info.kind==FileKind::regular||visible_[index]->info.kind==FileKind::directory);
        open_folder.IsEnabled(directory);extract_selected.IsEnabled(opened&&extractable);extract_all.IsEnabled(opened);
        search_subfolders.IsEnabled(opened&&filter_&&!filter_.Text().empty());mount_auto.IsEnabled(opened);mount_drive.IsEnabled(opened);verify.IsEnabled(opened);
        open_unc.IsEnabled(opened);copy_unc.IsEnabled(opened);close.IsEnabled(opened);

        mount_drive.Items().Clear();
        if(opened){
            auto mask=GetLogicalDrives();
            for(int i=25;i>=3;--i)if(!(mask&(1u<<i))){
                std::u16string drive{static_cast<char16_t>(u'A'+i),u':'};
                MenuFlyoutItem choice;choice.Text(text(drive));AutomationProperties::SetAutomationId(choice,L"BrowserMountDrive");
                choice.Click([this,drive](auto const&,auto const&){if(!image_.empty())mount_path(image_,drive);});mount_drive.Items().Append(choice);
            }
        }
    });
    entries_.ContextFlyout(menu);preview_.ContextFlyout(menu);browser_split.ContextFlyout(menu);

    browser_resize_=[this,weak_header=make_weak(header),weak_files=make_weak(files_border),weak_preview=make_weak(preview_border)]{
        if(page_!=0)return;
        auto h=weak_header.get();auto files=weak_files.get();auto preview=weak_preview.get();
        if(!h||!files||!preview)return;
        auto margin=body_.Margin();
        auto available=scroll_.ActualHeight()-h.ActualHeight()-margin.Top-margin.Bottom-body_.Spacing();
        auto height=body_.Width()>=600?std::clamp(available,220.0,1100.0):290.0;
        if(files.Height()!=height)files.Height(height);
        if(preview.Height()!=height)preview.Height(height);
    };
    header.SizeChanged([this](auto const&,auto const&){if(browser_resize_)browser_resize_();});
    browser_resize_();body_.AllowDrop(true);refresh_entries();
}
void MainWindow::update_browser_buttons(){
    const bool opened=static_cast<bool>(archive_);
    if(up_button_)up_button_.IsEnabled(opened&&directory_&&!directory_->parent.expired());
    if(address_)address_.IsEnabled(opened);
    if(filter_)filter_.IsEnabled(opened);
}
void MainWindow::refresh_entries(){if(!entries_||page_!=0)return;++preview_revision_;preview_stop_.request_stop();entries_.Items().Clear();visible_.clear();if(preview_)preview_.Text(L"");update_browser_buttons();if(!archive_||!directory_){address_.Text(L"");image_summary_.Text(tr(L"Open an archive or filesystem image to browse, extract or mount its files.",L"打开压缩包或文件系统镜像，浏览、提取或挂载其中的文件。"));ToolTipService::SetToolTip(image_summary_,box_value(L""));entries_.Header(box_value(tr(L"No archive open",L"尚未打开存档")));return;}try{auto info=archive_->info();auto image_title=image_.filename().u16string();if(image_title.empty())image_title=image_.u16string();image_summary_.Text(text(image_title+u" · "+to_utf16(format_name(info.format))+u" · "+to_utf16(std::to_string(info.image_size))+u" B"));ToolTipService::SetToolTip(image_summary_,box_value(text(image_.u16string())));std::u16string path;for(auto p=directory_;p&&p->parent.lock();p=p->parent.lock())path=u"\\"+p->windows_name+path;address_.Text(text(path.empty()?u"\\":path));auto filter=lower(std::wstring(filter_.Text()));for(auto& n:archive_->children(directory_)){auto name=text(display_name(n));if(!filter.empty()&&lower(std::wstring(name)).find(filter)==std::wstring::npos&&lower(std::wstring(text(n->windows_name))).find(filter)==std::wstring::npos)continue;visible_.push_back(n);auto suffix=n->info.kind==FileKind::directory?tr(L"Folder",L"文件夹"):n->info.kind==FileKind::symlink?tr(L"Link",L"符号链接"):n->info.kind==FileKind::special?tr(L"Special",L"特殊文件"):text(std::to_string(n->info.size)+" B");entries_.Items().Append(archive_list_item(name,suffix));}entries_.Header(box_value(text(std::to_string(visible_.size()))+tr(visible_.size()==1?L" item":L" items",L" 个项目")));}catch(...){report(std::current_exception());}}
void MainWindow::search_subtree(){
    if(!archive_||!directory_||filter_.Text().empty())return;
    auto tree=archive_;auto directory=directory_;auto query=u16(filter_.Text());
    run([this,tree,directory,query](std::stop_token token){
        auto result=tree->search(directory,query,10000,token);
        return [this,tree,result=std::move(result)]{
            ++preview_revision_;preview_stop_.request_stop();entries_.Items().Clear();visible_.clear();preview_.Text(L"");
            for(auto& node:result.nodes){visible_.push_back(node);auto name=text(tree->path_of(node));auto suffix=node->info.kind==FileKind::directory?tr(L"Folder",L"文件夹"):node->info.kind==FileKind::symlink?tr(L"Link",L"符号链接"):node->info.kind==FileKind::special?tr(L"Special",L"特殊文件"):text(std::to_string(node->info.size)+" B");entries_.Items().Append(archive_list_item(name,suffix));}
            update_browser_buttons();
            auto count=text(std::to_string(result.nodes.size()));
            auto message=result.truncated?tr(L"+ results; refine the search",L" 个以上结果，请缩小搜索范围"):tr(result.nodes.size()==1?L" result":L" results",L" 个搜索结果");
            entries_.Header(box_value(count+message));status_.Text(hstring(std::wstring(count)+std::wstring(message)));
        };
    },tr(L"Searching subfolders",L"正在搜索子目录"));
}
fire_and_forget MainWindow::preview_selected(){
    auto lifetime=get_strong();preview_stop_.request_stop();preview_stop_=std::stop_source();auto token=preview_stop_.get_token();auto revision=++preview_revision_;auto i=entries_.SelectedIndex();if(!preview_)co_return;if(!archive_||i<0||static_cast<size_t>(i)>=visible_.size()){preview_.Text(L"");co_return;}auto node=visible_[i];auto tree=archive_;auto heading=display_name(node)+to_utf16("\n"+std::to_string(node->info.size)+" B\n");preview_.Text(text(heading));if(node->info.kind==FileKind::special){preview_.Text(hstring(std::wstring(text(heading))+std::wstring(tr(L"\nSpecial filesystem object; no byte stream is exposed.",L"\n特殊文件系统对象，不提供数据流。"))));co_return;}if(node->info.kind!=FileKind::regular&&node->info.kind!=FileKind::symlink)co_return;
    apartment_context ui;std::u16string value;std::exception_ptr error;co_await resume_background();try{if(node->info.kind==FileKind::symlink){auto target=tree->read_link(node);value=u"→ "+to_utf16(target);}else{std::vector<std::byte> bytes(static_cast<size_t>(std::min<uint64_t>(node->info.size,4096)));auto n=tree->read(node,0,bytes,token);std::string content;if(n)content.assign(reinterpret_cast<const char*>(bytes.data()),n);try{if(content.find('\0')!=std::string::npos)throw std::runtime_error("binary");value=to_utf16(content);}catch(...){std::ostringstream out;out<<std::hex<<std::setfill('0');for(size_t k=0;k<n;++k){out<<std::setw(2)<<std::to_integer<unsigned>(bytes[k])<<((k%16==15)?'\n':' ');}value=to_utf16(out.str());}}}catch(...){error=std::current_exception();}try{co_await ui;}catch(...){co_return;}if(closing_||page_!=0||revision!=preview_revision_||token.stop_requested())co_return;if(error){report(error);co_return;}preview_.Text(text(heading+u"\n"+value));
}
fire_and_forget MainWindow::accept_drop(DragEventArgs args,bool create){
    auto lifetime=get_strong();
    auto deferral=args.GetDeferral();
    const auto revision=page_revision_;
    const auto page=create?1:0;
    try{
        if(!busy_&&!closing_&&page_==page&&args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())){
            auto items=co_await args.DataView().GetStorageItemsAsync();
            if(!closing_&&!busy_&&page_==page&&page_revision_==revision){
                std::vector<fs::path> paths;
                for(auto item:items)if(!item.Path().empty())paths.emplace_back(u16(item.Path()));
                if(create){
                    for(auto& p:paths)if(std::find(sources_.begin(),sources_.end(),p)==sources_.end())sources_.push_back(p);
                    refresh_sources();
                }else if(!paths.empty())open_image(paths.front());
            }
        }
    }catch(...){if(!closing_&&page_==page&&page_revision_==revision)report(std::current_exception());}
    deferral.Complete();
}
void MainWindow::extract_batch_gui(std::shared_ptr<BatchExtraction> batch){
    if(!batch||batch->sources.empty())return;
    auto opener=make_archive_opener(application_directory());
    run([this,batch,opener](std::stop_token stop)->std::function<void()>{
        if(batch->outputs.empty()){
            batch->outputs=plan_batch_outputs(batch->sources,batch->destination,u".extracted");
            for(const auto& path:batch->sources)
                if(!fs::is_regular_file(path))throw std::invalid_argument("Source is not an archive file");
        }
        for(;batch->next<batch->sources.size();++batch->next){
            if(stop.stop_requested())throw std::runtime_error("operation cancelled");
            auto tree=opener(batch->sources[batch->next],SourcePolicy::transient_handle);
            tree->check_password(stop);
            tree->extract(tree->root(),batch->outputs[batch->next],stop);
        }
        return [this,batch]{
            auto count=text(std::to_string(batch->outputs.size()));
            status_.Text(hstring(std::wstring(count)+std::wstring(tr(L" archives extracted to ",L" 个存档已提取至 "))+std::wstring(text(batch->destination.u16string()))));
        };
    },tr(L"Extracting archives",L"正在提取存档"),[this,batch](std::exception_ptr error){
        try{std::rethrow_exception(error);}
        catch(const ArchivePasswordError& e){
            if(batch->next>=batch->sources.size()){report(error);return;}
            auto path=e.path().empty()?batch->sources[batch->next]:e.path();
            unlock_archive_path(std::move(path),0,{},e.supplied(),{},[this,batch]{extract_batch_gui(batch);});
        }catch(...){report(error);}
    });
}
void MainWindow::unlock_archive(){
    try{
        if(busy_||closing_)return;
        auto paths=pick(false,false,false,true);
        if(!paths.empty())unlock_archive_path(paths.front(),0,{},false);
    }catch(...){report(std::current_exception());}
}
void MainWindow::open_error(fs::path path,int mode,std::u16string drive,std::exception_ptr error){
    try{std::rethrow_exception(error);}
    catch(const ArchivePasswordError& e){
        auto credential=e.path().empty()?path:e.path();
        unlock_archive_path(std::move(credential),mode,std::move(drive),e.supplied(),std::move(path));
    }
    catch(...){report(error);}
}
fire_and_forget MainWindow::unlock_archive_path(fs::path path,int mode,std::u16string drive,bool rejected,fs::path resume_path,std::function<void()> on_unlocked){
    auto lifetime=get_strong();
    if(busy_||closing_)co_return;
    busy_=true;
    try{
        // Command-line requests can complete before the first window layout.
        apartment_context ui;
        auto root=LayoutRoot();
        auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);
        while(!root.IsLoaded()||!root.XamlRoot()){
            if(closing_){busy_=false;co_return;}
            if(std::chrono::steady_clock::now()>=deadline)throw std::runtime_error("Window initialization timed out");
            co_await resume_after(std::chrono::milliseconds(20));
            co_await ui;
        }
        ContentDialog dialog;identify(dialog,L"ArchivePasswordDialog");
        dialog.Title(box_value(tr(L"Unlock archive",L"解锁存档")));
        dialog.PrimaryButtonText(tr(L"Unlock",L"解锁"));
        dialog.CloseButtonText(tr(L"Cancel",L"取消"));
        dialog.DefaultButton(ContentDialogButton::Primary);
        dialog.IsPrimaryButtonEnabled(false);
        auto content=panel();content.Children().Append(label(text(path.filename().u16string()),16));
        content.Children().Append(label(tr(L"Enter the archive password to continue.",L"请输入存档密码以继续。")));
        PasswordBox input;field_header(input,tr(L"Archive password",L"存档密码"));field_layout(input);input.MaxLength(1024);identify(input,L"ArchivePassword");
        content.Children().Append(input);
        auto remember=identify(check(tr(L"Remember password after signing out",L"注销后仍记住密码")),L"ArchiveRememberPassword");
        content.Children().Append(remember);
        content.Children().Append(label(tr(L"Otherwise, the password is kept for the current Windows sign-in session.",L"默认仅在当前 Windows 登录会话中保存密码。"),12));
        auto message=identify(label(rejected?tr(L"Incorrect password or damaged encrypted data. Try again.",L"密码错误或加密数据已损坏，请重新输入。"):hstring{}),L"ArchivePasswordError");
        message.Visibility(message.Text().empty()?Visibility::Collapsed:Visibility::Visible);
        message.RegisterPropertyChangedCallback(TextBlock::TextProperty(),[](DependencyObject const& sender,DependencyProperty const&){auto t=sender.as<TextBlock>();t.Visibility(t.Text().empty()?Visibility::Collapsed:Visibility::Visible);});
        content.Children().Append(message);
        ProgressRing progress;progress.Width(24);progress.Height(24);progress.IsActive(false);progress.Visibility(Visibility::Collapsed);
        identify(progress,L"ArchivePasswordProgress");progress.HorizontalAlignment(HorizontalAlignment::Left);content.Children().Append(progress);
        dialog.Content(content);
        auto state=std::make_shared<PasswordDialogState>();
        cancel_password_dialog_=[state]{state->stop.request_stop();};
        auto weak=make_weak(dialog);
        input.PasswordChanged([weak,state](Windows::Foundation::IInspectable const& sender,RoutedEventArgs const&){
            if(auto d=weak.get())d.IsPrimaryButtonEnabled(!state->checking&&!sender.as<PasswordBox>().Password().empty());
        });
        dialog.PrimaryButtonClick([path,input,remember,message,progress,state,chinese=chinese_](ContentDialog const& sender,ContentDialogButtonClickEventArgs const& args){
            validate_password_dialog(sender,args,input,remember,message,progress,state,path,chinese);
        });
        dialog.Closing([state](auto const&,ContentDialogClosingEventArgs const& args){
            if(state->checking){state->stop.request_stop();args.Cancel(true);}
        });
        dialog.Opened([input](auto const&,auto const&){try{input.Focus(FocusState::Programmatic);}catch(const hresult_error&){} });
        auto result=co_await show_window_dialog(root,dialog,L"ArchivePasswordDialog");
        input.Password(L"");busy_=false;cancel_password_dialog_={};
        if(closing_)co_return;
        if(result==ContentDialogResult::Primary){
            if(on_unlocked)on_unlocked();
            else open_image(resume_path.empty()?std::move(path):std::move(resume_path),mode,std::move(drive));
        }else if(mode==3)Close();
        else status_.Text(on_unlocked?tr(L"Batch extraction cancelled",L"已取消批量提取"):tr(L"Archive opening cancelled",L"已取消打开存档"));
    }catch(...){busy_=false;cancel_password_dialog_={};if(!closing_)report(std::current_exception());}
}
void MainWindow::open_image(fs::path path,int mode,std::u16string drive){
    auto opener=make_archive_source_opener(application_directory());
    run([this,path,mode,drive,opener](std::stop_token stop)->std::function<void()>{
        auto source=open_archive_path_source(path,opener,SourcePolicy::transient_handle);
        if(mode==3||mode==4){
            auto format=detect_format(*source);
            if(format==ArchiveFormat::zip||format==ArchiveFormat::seven_zip||format==ArchiveFormat::rar||source->has_archive_volumes()){
                auto tree=opener(source);tree->check_password(stop);
            }
            source.reset();
            open_unc(path,stop);
            if(mode==3)return [this]{Close();};
            return {};
        }
        auto tree=opener(std::move(source));tree->check_password(stop);
        if(stop.stop_requested())throw std::runtime_error("cancelled");
        return [this,path,tree,mode,drive]{
            image_=path;archive_=tree;directory_=tree->root();remember_image(path);navigate(0);
            if(mode==1){if(drive.empty())mount_image();else mount_path(path,drive);}
            if(mode==2)extract(true);
        };
    },(mode==3||mode==4)?tr(L"Opening UNC path",L"正在打开 UNC 路径"):tr(L"Opening archive",L"正在打开存档"),
        [this,path,mode,drive](std::exception_ptr error){open_error(path,mode,drive,error);});
}
void MainWindow::extract(bool all){try{if(!archive_)return;auto index=entries_.SelectedIndex();auto node=all?archive_->root():(index>=0&&static_cast<size_t>(index)<visible_.size()?visible_[index]:Node{});if(!node)return;auto p=pick(true);if(p.empty())return;auto destination=p.front()/(all?image_.stem():fs::path(node->windows_name));auto tree=archive_;run([tree,node,destination](std::stop_token s){tree->extract(node,destination,s);return std::function<void()>{};},tr(L"Extracting",L"正在提取"));}catch(...){report(std::current_exception());}}
void MainWindow::refresh_drive_choices(){if(!drive_choice_)return;auto old=drive_choice_.SelectedIndex()>0?u16(unbox_value<hstring>(drive_choice_.SelectedItem())):std::u16string{};drive_choice_.Items().Clear();drive_choice_.Items().Append(box_value(tr(L"Automatic",L"自动")));auto mask=GetLogicalDrives();int choice=0;for(int i=25;i>=3;--i)if(!(mask&(1u<<i))){std::u16string name{static_cast<char16_t>(u'A'+i),u':'};drive_choice_.Items().Append(box_value(text(name)));if(name==old)choice=static_cast<int>(drive_choice_.Items().Size())-1;}drive_choice_.SelectedIndex(choice);}
void MainWindow::mount_image(){if(image_.empty())return;std::u16string drive;if(drive_choice_&&drive_choice_.SelectedIndex()>0)drive=u16(unbox_value<hstring>(drive_choice_.SelectedItem()));mount_path(image_,drive);}
void MainWindow::mount_path(fs::path path,std::u16string drive){run([this,path,drive](std::stop_token s){if(s.stop_requested())throw std::runtime_error("cancelled");auto m=std::make_shared<MountedVolume>(path,application_directory(),drive);if(s.stop_requested())throw std::runtime_error("cancelled");return [this,m]{mounts_.push_back(m);status_.Text(text(m->drive()));refresh_mounts();refresh_drive_choices();};},tr(L"Mounting read-only volume",L"正在挂载只读卷"),[this,path,drive](std::exception_ptr error){open_error(path,1,drive,error);});}
void MainWindow::refresh_sources(){
    if(!source_list_||page_!=1)return;
    source_list_.Items().Clear();
    for(auto const& p:sources_){
        auto full=text(p.u16string());auto name=p.filename().u16string();if(name.empty())name=p.u16string();
        ListViewItem item;item.MinHeight(64);item.Padding({12,6,12,6});item.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        auto row=panel();row.Spacing(2);
        auto title=identify(label(text(name),14),L"SourceName");title.TextWrapping(TextWrapping::NoWrap);title.TextTrimming(TextTrimming::CharacterEllipsis);
        auto detail=identify(label(text(p.parent_path().u16string()),12),L"SourceLocation");detail.TextWrapping(TextWrapping::NoWrap);detail.TextTrimming(TextTrimming::CharacterEllipsis);
        row.Children().Append(title);row.Children().Append(detail);item.Content(row);item.Tag(box_value(full));
        ToolTipService::SetToolTip(item,box_value(full));AutomationProperties::SetName(item,full);source_list_.Items().Append(item);
    }
    source_list_.Header(box_value(sources_.empty()?tr(L"No sources yet. Add or drop files and folders here.",L"尚未添加文件。可添加文件、文件夹或直接拖放。"):text(std::to_string(sources_.size()))+tr(sources_.size()==1?L" source selected":L" sources selected",L" 个源文件或文件夹")));
    source_list_.Height(sources_.empty()?68.0:std::clamp(40.0+68.0*sources_.size(),112.0,320.0));
    source_remove_button_.IsEnabled(false);source_clear_button_.IsEnabled(!sources_.empty());
    if(pack_sources_changed_)pack_sources_changed_();
}
void MainWindow::creator(){auto children=body_.Children();children.Append(label(tr(L"Create archive",L"创建存档"),24));auto source_card=panel();source_card.Children().Append(identify(label(tr(L"Source files and folders",L"源文件与文件夹"),18),L"CreateSourceHeading"));std::vector<UIElement> tools;auto append=[this](bool folder){try{auto selected=pick(folder,true);for(auto& p:selected)if(std::find(sources_.begin(),sources_.end(),p)==sources_.end())sources_.push_back(p);refresh_sources();}catch(...){report(std::current_exception());}};tools.push_back(button(tr(L"Add files",L"添加文件"),[append]{append(false);},L"AddSourceFiles"));
    tools.push_back(button(tr(L"Add folders",L"添加文件夹"),[append]{append(true);},L"AddSourceFolders"));
    source_remove_button_=button(tr(L"Remove",L"移除"),[this]{std::vector<fs::path> selected;for(auto item:source_list_.SelectedItems())if(auto row=item.try_as<ListViewItem>())selected.emplace_back(u16(unbox_value<hstring>(row.Tag())));std::erase_if(sources_,[&](auto& p){return std::find(selected.begin(),selected.end(),p)!=selected.end();});refresh_sources();},L"RemoveSources");
    source_clear_button_=button(tr(L"Clear",L"清空"),[this]{sources_.clear();refresh_sources();},L"ClearSources");
    tools.push_back(source_remove_button_);tools.push_back(source_clear_button_);source_card.Children().Append(command_grid(tools,4,124));
    source_list_=identify(ListView(),L"SourceList");source_list_.SelectionMode(ListViewSelectionMode::Multiple);source_list_.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    source_list_.SelectionChanged([this](auto const&,auto const&){if(page_==1)source_remove_button_.IsEnabled(source_list_.SelectedItems().Size()>0);});body_.AllowDrop(true);source_card.Children().Append(source_list_);refresh_sources();
    auto format=combo(tr(L"Format",L"格式"),{L"SquashFS",L"DwarFS",L"EROFS"});auto preset=combo(tr(L"Compression preset",L"压缩预设"),{tr(L"1 — Store",L"1 — 存储"),tr(L"2 — Fastest",L"2 — 最快"),tr(L"3 — Fast",L"3 — 快速"),tr(L"4 — Balanced",L"4 — 均衡"),tr(L"5 — High",L"5 — 高压缩"),tr(L"6 — Very high",L"6 — 很高"),tr(L"7 — Maximum",L"7 — 最大"),tr(L"8 — Extreme",L"8 — 极限")},3);identify(format,L"ImageFormat");identify(preset,L"CompressionPreset");auto destination_card=panel();destination_card.Children().Append(identify(label(tr(L"Output and compression",L"输出与压缩"),18),L"CreateOutputHeading"));destination_card.Children().Append(remote_grid({format,preset},2,176));auto separate=identify(check(tr(L"Create a separate archive for each source",L"将每个源文件或目录分别创建为一个存档")),L"SeparateArchives");destination_card.Children().Append(separate);auto output=identify(box(tr(L"Output image",L"输出镜像")),L"PackOutput");auto choose_output=button(tr(L"Choose output",L"选择输出路径"),[this,output,separate]{try{auto p=checked(separate)?pick(true):pick(false,false,true);if(!p.empty())output.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"ChooseOutput");destination_card.Children().Append(field_action_row(output,choose_output,false,320));children.Append(split_page(remote_card(source_card),remote_card(destination_card)));
    auto update_output=[this,weak_output=make_weak(output),weak_format=make_weak(format),
        weak_separate=make_weak(separate),last=std::make_shared<hstring>()](bool force){
        auto output=weak_output.get();auto format=weak_format.get();auto separate=weak_separate.get();
        if(!output||!format||!separate||format.SelectedIndex()<0)return;
        const bool batch=checked(separate);
        field_header(output,batch?tr(L"Output directory",L"输出目录"):tr(L"Output image",L"输出镜像"));
        const auto next=text(suggested_creation_output(sources_,static_cast<ArchiveFormat>(format.SelectedIndex()),batch).u16string());
        const auto current=output.Text();
        if(force||current==*last||current.empty())output.Text(next);
        *last=next;
    };
    separate.Checked([update_output](auto const&,auto const&){update_output(true);});
    separate.Unchecked([update_output](auto const&,auto const&){update_output(true);});
    format.SelectionChanged([update_output](auto const&,auto const&){update_output(false);});
    update_output(true);
    auto advanced=panel();Expander exp;identify(exp,L"AdvancedParameters");exp.Header(box_value(tr(L"Advanced options",L"高级选项")));exp.HorizontalAlignment(HorizontalAlignment::Stretch);exp.HorizontalContentAlignment(HorizontalAlignment::Stretch);advanced.HorizontalAlignment(HorizontalAlignment::Stretch);exp.Content(advanced);children.Append(exp);auto codec=combo(tr(L"Codec",L"压缩算法"),{L"zstd"});auto block=combo(tr(L"Block / cluster size",L"块大小"),{L"128 KiB"});auto block_sizes=std::make_shared<std::vector<unsigned>>();auto level=numeric(tr(L"Compression level",L"压缩级别"),-131072,109);auto workers=numeric(tr(L"Workers (0 = automatic)",L"工作线程（0 = 自动）"),0,1024,0);auto memory=numeric(tr(L"Memory limit (MiB)",L"内存限制（MiB）"),64,UINT_MAX);memory.PlaceholderText(tr(L"Automatic",L"自动"));auto timestamp=numeric(tr(L"Fixed Unix timestamp",L"固定 Unix 时间戳"),0,UINT_MAX);timestamp.PlaceholderText(tr(L"Optional",L"可选"));auto custom=identify(check(tr(L"Override preset options",L"自定义预设参数")),L"OverridePreset");std::vector<CheckBox> checks;for(auto title:{tr(L"Disable fragments",L"禁用片段"),tr(L"Always use fragments",L"始终使用片段"),tr(L"Disable deduplication",L"禁用去重"),tr(L"Disable sparse files",L"禁用稀疏文件"),tr(L"Disable xattrs",L"禁用扩展属性"),tr(L"Force root ownership",L"所有者设为 root"),tr(L"Disable export table",L"禁用导出表"),tr(L"Do not compress data",L"不压缩数据"),tr(L"Do not compress inodes",L"不压缩 inode"),tr(L"Do not compress fragments",L"不压缩片段"),tr(L"Keep source directory",L"保留源目录"),tr(L"LZ4 high compression",L"LZ4 高压缩"),tr(L"EROFS fragments",L"EROFS 片段"),tr(L"EROFS deduplication",L"EROFS 去重")}){auto c=check(title);checks.push_back(c);}auto dictionary=box(tr(L"XZ dictionary (e.g. 100%, 256K)",L"XZ 字典大小（如 100%、256K）"));auto filters=panel();filters.Children().Append(label(tr(L"XZ BCJ filters",L"XZ BCJ 过滤器")));std::vector<UIElement> filter_items;const std::array<std::string,6> bcj_names{"x86","arm","armthumb","powerpc","sparc","ia64"};std::vector<CheckBox> bcj_checks;for(auto const& name:bcj_names){auto c=check(text(name));bcj_checks.push_back(c);filter_items.push_back(c);}filters.Children().Append(responsive_grid(filter_items,3,128));auto gzip_window=numeric(tr(L"Gzip window",L"Gzip 窗口"),8,15);auto lzo=combo(tr(L"LZO algorithm",L"LZO 算法"),{L"",L"lzo1x_1",L"lzo1x_1_11",L"lzo1x_1_12",L"lzo1x_1_15",L"lzo1x_999"});auto excludes=box(tr(L"Exclude file",L"排除列表文件"));auto choose_excludes=button(tr(L"Choose exclusion file",L"选择排除列表"),[this,excludes]{try{auto paths=pick(false);if(!paths.empty())excludes.Text(text(paths.front().u16string()));}catch(...){report(std::current_exception());}});advanced.Children().Append(custom);
    exp.Expanding([weak=make_weak(custom),dispatcher=DispatcherQueue()](auto const&,auto const&){dispatcher.TryEnqueue([weak]{if(auto c=weak.get()){BringIntoViewOptions options;options.AnimationDesired(false);options.VerticalAlignmentRatio(0.05);c.StartBringIntoView(options);}});});
    advanced.Children().Append(label(tr(L"Compression parameters",L"压缩参数"),18));
    advanced.Children().Append(remote_grid({codec,block,level},3,190));
    advanced.Children().Append(label(tr(L"Performance and reproducibility",L"性能与可复现性"),18));
    advanced.Children().Append(remote_grid({workers,memory,timestamp},3,200));
    auto squash_flags=panel();squash_flags.Children().Append(label(L"SquashFS",18));
    std::vector<UIElement> squash_checks;for(std::size_t i=0;i<12;++i)squash_checks.push_back(checks[i]);
    squash_flags.Children().Append(responsive_grid(squash_checks,2,220));
    auto erofs_flags=panel();erofs_flags.Children().Append(label(L"EROFS",18));erofs_flags.Children().Append(remote_grid({checks[12],checks[13]},2,190));
    advanced.Children().Append(squash_flags);advanced.Children().Append(erofs_flags);
    advanced.Children().Append(dictionary);advanced.Children().Append(filters);
    gzip_window.MaxWidth(280);gzip_window.HorizontalAlignment(HorizontalAlignment::Left);lzo.MaxWidth(280);lzo.HorizontalAlignment(HorizontalAlignment::Left);advanced.Children().Append(gzip_window);advanced.Children().Append(lzo);
    auto exclusion=field_action_row(excludes,choose_excludes,false,340);advanced.Children().Append(exclusion);
    identify(codec,L"PackCodec");identify(block,L"PackBlockSize");identify(level,L"PackLevel");identify(workers,L"PackWorkers");identify(memory,L"PackMemory");identify(timestamp,L"PackTimestamp");identify(dictionary,L"PackDictionary");identify(filters,L"PackBcj");identify(gzip_window,L"PackGzipWindow");identify(lzo,L"PackLzo");identify(excludes,L"PackExclude");
    auto custom_controls=std::vector<Control>{codec,block,level,dictionary,gzip_window,lzo,excludes,choose_excludes};for(auto c:checks)custom_controls.push_back(c);for(auto c:bcj_checks)custom_controls.push_back(c);
    auto toggle_custom=[custom_controls,weak=make_weak(custom)]{if(auto c=weak.get())for(auto const& item:custom_controls)item.IsEnabled(checked(c));};
    custom.Checked([toggle_custom](auto const&,auto const&){toggle_custom();});custom.Unchecked([toggle_custom](auto const&,auto const&){toggle_custom();});toggle_custom();
    auto weak_format=make_weak(format);auto weak_preset=make_weak(preset);auto weak_codec=make_weak(codec);
    auto refresh_codec=[=](bool reset_level){
        auto format=weak_format.get();auto codec=weak_codec.get();
        if(!format||!codec||format.SelectedIndex()<0||codec.SelectedIndex()<0)return;
        const auto f=static_cast<ArchiveFormat>(format.SelectedIndex());
        const auto name=selected_text(codec);
        const bool squash=f==ArchiveFormat::squashfs;
        squash_flags.Visibility(squash?Visibility::Visible:Visibility::Collapsed);erofs_flags.Visibility(f==ArchiveFormat::erofs&&name!="none"?Visibility::Visible:Visibility::Collapsed);exclusion.Visibility(squash?Visibility::Visible:Visibility::Collapsed);
        const auto show=[](bool visible){return visible?Visibility::Visible:Visibility::Collapsed;};
        dictionary.Visibility(show(squash&&name=="xz"));filters.Visibility(show(squash&&name=="xz"));
        gzip_window.Visibility(show(squash&&name=="gzip"));lzo.Visibility(show(squash&&name=="lzo"));
        checks[11].Visibility(show(squash&&name=="lz4"));
        checks[12].Visibility(show(f==ArchiveFormat::erofs&&name!="none"));
        checks[13].Visibility(show(f==ArchiveFormat::erofs&&name!="none"));
        std::optional<std::pair<double,double>> range;
        if(name=="gzip"||name=="lzo"||name=="deflate")range={{1,9}};
        else if(name=="zstd")range={{f==ArchiveFormat::erofs?1.0:-131072.0,22}};
        else if(name=="lz4hc"||name=="libdeflate")range={{1,12}};
        else if(name=="lzma")range={{0,f==ArchiveFormat::erofs?109.0:9.0}};
        if(reset_level||!range)level.Value(std::numeric_limits<double>::quiet_NaN());
        level.Visibility(show(range.has_value()));
        if(range){level.Minimum(range->first);level.Maximum(range->second);}
    };
    codec.SelectionChanged([refresh_codec](auto const&,auto const&){refresh_codec(true);});
    auto update=[=]{auto format=weak_format.get();auto preset=weak_preset.get();if(!format||!preset||format.SelectedIndex()<0||preset.SelectedIndex()<0)return;auto f=static_cast<ArchiveFormat>(format.SelectedIndex());auto p=static_cast<CompressionPreset>(preset.SelectedIndex()+1);auto o=CreationOptions::for_preset(f,p);codec.Items().Clear();std::vector<std::string> names=f==ArchiveFormat::squashfs?std::vector<std::string>{"gzip","lzo","xz","lz4","zstd"}:f==ArchiveFormat::dwarfs?std::vector<std::string>{"null","lz4","lz4hc","zstd","lzma"}:std::vector<std::string>{"none","lz4","lz4hc","zstd","lzma","deflate","libdeflate"};for(auto& name:names){codec.Items().Append(box_value(text(name)));}codec.SelectedIndex(static_cast<int>(std::find(names.begin(),names.end(),o.codec)-names.begin()));refresh_codec(true);block.Items().Clear();block_sizes->clear();unsigned first=f==ArchiveFormat::dwarfs?10u:12u,last=f==ArchiveFormat::dwarfs?30u:20u;int choice=0;for(unsigned bit=first;bit<=last;++bit){unsigned size=1u<<bit;block_sizes->push_back(size);std::string title=bit>=30?std::to_string(size>>30)+" GiB":bit>=20?std::to_string(size>>20)+" MiB":std::to_string(size>>10)+" KiB";block.Items().Append(box_value(text(title)));if(size==o.block_size)choice=static_cast<int>(block_sizes->size())-1;}block.SelectedIndex(choice);level.Value(o.level?static_cast<double>(*o.level):std::numeric_limits<double>::quiet_NaN());std::array<bool,14> values{o.no_fragments,o.always_fragments,o.no_duplicates,o.no_sparse,o.no_xattrs,o.all_root,o.no_exports,o.no_data_compression,o.no_inode_compression,o.no_fragment_compression,o.keep_directory,o.lz4_high_compression,o.fragments,o.deduplicate};for(size_t i=0;i<checks.size();++i){checks[i].IsChecked(values[i]);checks[i].Visibility((i<12?f==ArchiveFormat::squashfs:f==ArchiveFormat::erofs)?Visibility::Visible:Visibility::Collapsed);}for(auto e:std::vector<UIElement>{excludes,choose_excludes})e.Visibility(f==ArchiveFormat::squashfs?Visibility::Visible:Visibility::Collapsed);dictionary.Text(text(o.xz_dictionary));auto enabled_filters=","+o.xz_filters+",";for(std::size_t i=0;i<bcj_checks.size();++i)bcj_checks[i].IsChecked(enabled_filters.find(","+bcj_names[i]+",")!=std::string::npos);gzip_window.Value(std::numeric_limits<double>::quiet_NaN());lzo.SelectedIndex(0);memory.Visibility(f==ArchiveFormat::erofs?Visibility::Collapsed:Visibility::Visible);timestamp.Visibility(f==ArchiveFormat::dwarfs?Visibility::Collapsed:Visibility::Visible);refresh_codec(false);};format.SelectionChanged([update](auto const&,auto const&){update();});preset.SelectionChanged([update](auto const&,auto const&){update();});update();
    auto create_button=button(tr(L"Create image",L"创建镜像"),[=,this]{try{auto f=static_cast<ArchiveFormat>(format.SelectedIndex());auto p=static_cast<CompressionPreset>(preset.SelectedIndex()+1);auto options=CreationOptions::for_preset(f,p);options.workers=number(workers,1024);options.memory_mib=f==ArchiveFormat::erofs?std::nullopt:optional_number(memory,UINT_MAX);options.timestamp=f==ArchiveFormat::dwarfs?std::nullopt:optional_number(timestamp,UINT_MAX);if(checked(custom)){options.codec=selected_text(codec);if(block.SelectedIndex()<0||static_cast<size_t>(block.SelectedIndex())>=block_sizes->size())throw std::invalid_argument("invalid block size");options.block_size=block_sizes->at(static_cast<size_t>(block.SelectedIndex()));options.level=level.Visibility()==Visibility::Visible?signed_number(level,-131072,109):std::nullopt;options.no_fragments=checked(checks[0]);options.always_fragments=checked(checks[1]);options.no_duplicates=checked(checks[2]);options.no_sparse=checked(checks[3]);options.no_xattrs=checked(checks[4]);options.all_root=checked(checks[5]);options.no_exports=checked(checks[6]);options.no_data_compression=checked(checks[7]);options.no_inode_compression=checked(checks[8]);options.no_fragment_compression=checked(checks[9]);options.keep_directory=checked(checks[10]);options.lz4_high_compression=f==ArchiveFormat::squashfs&&options.codec=="lz4"&&checked(checks[11]);options.fragments=f==ArchiveFormat::erofs&&options.codec!="none"&&checked(checks[12]);options.deduplicate=f==ArchiveFormat::erofs&&options.codec!="none"&&checked(checks[13]);options.xz_dictionary.clear();options.xz_filters.clear();options.gzip_window.reset();options.lzo_algorithm.clear();if(f==ArchiveFormat::squashfs){if(options.codec=="xz"){options.xz_dictionary=to_utf8(u16(dictionary.Text()));for(std::size_t i=0;i<bcj_checks.size();++i)if(checked(bcj_checks[i])){if(!options.xz_filters.empty())options.xz_filters+=',';options.xz_filters+=bcj_names[i];}}if(options.codec=="gzip")options.gzip_window=signed_number(gzip_window,8,15);if(options.codec=="lzo"){options.lzo_algorithm=selected_text(lzo);if(!options.lzo_algorithm.empty()&&options.lzo_algorithm!="lzo1x_999")options.level.reset();}if(!excludes.Text().empty())options.exclude_file=fs::path(u16(excludes.Text()));}options.extreme=false;}auto dest=fs::path(u16(output.Text()));if(dest.empty())throw std::invalid_argument("choose output image");const bool batch=checked(separate);if(!batch&&dest.extension().empty())dest+=f==ArchiveFormat::squashfs?L".squashfs":f==ArchiveFormat::dwarfs?L".dwarfs":L".erofs";auto input=sources_;auto dispatcher=DispatcherQueue();auto weak=get_weak();run([this,input,dest,options,dispatcher,weak,batch](std::stop_token s){auto app=application_directory();auto log=[dispatcher,weak](std::string_view line){auto message=text(line);dispatcher.TryEnqueue([weak,message]{if(auto strong=weak.get())strong->status_.Text(message);});};ImageCreator creator(app/L"tools",app);if(batch)creator.create_batch(input,dest,options,log,s);else creator.create(input,dest,options,log,s);return [this,dest]{status_.Text(text(dest.u16string()));};},tr(L"Creating archive",L"正在创建存档"));}catch(...){report(std::current_exception());}},L"CreateImage");accent(create_button);
    auto reset=button(tr(L"Reset options",L"恢复默认设置"),[preset,custom,update,workers,memory,timestamp,excludes]{
        custom.IsChecked(false);preset.SelectedIndex(3);update();
        workers.Value(0);memory.Value(std::numeric_limits<double>::quiet_NaN());
        timestamp.Value(std::numeric_limits<double>::quiet_NaN());excludes.Text(L"");
    },L"ResetPack");
    page_actions_.Orientation(Orientation::Vertical);page_actions_.Children().Append(command_grid({create_button,reset},2,168));
    auto weak_output=make_weak(output);auto weak_create=make_weak(create_button);
    auto validate_create=[this,weak_output,weak_create]{
        auto output=weak_output.get();auto create=weak_create.get();
        if(output&&create)create.IsEnabled(!sources_.empty()&&!output.Text().empty());
    };
    output.TextChanged([validate_create](auto const&,auto const&){validate_create();});
    pack_sources_changed_=[update_output,validate_create]{update_output(false);validate_create();};
    validate_create();
}
void MainWindow::refresh_mounts(){
    if(!mount_list_||page_!=2)return;
    mount_list_.Items().Clear();
    for(auto& m:mounts_){
        ListViewItem item;item.MinHeight(60);item.Padding({12,8,12,8});auto line=panel();line.Spacing(2);
        auto drive=identify(label(text(m->drive()+u"  ·  "+m->source().filename().u16string()),16),L"MountedDrive");drive.TextWrapping(TextWrapping::NoWrap);drive.TextTrimming(TextTrimming::CharacterEllipsis);
        auto source=identify(label(text(m->source().u16string()),12),L"MountedSource");source.TextWrapping(TextWrapping::NoWrap);source.TextTrimming(TextTrimming::CharacterEllipsis);
        ToolTipService::SetToolTip(source,box_value(text(m->source().u16string())));
        line.Children().Append(drive);line.Children().Append(source);item.Content(line);
        item.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        AutomationProperties::SetName(item,text(m->drive()+u"  "+m->source().u16string()));
        mount_list_.Items().Append(item);
    }
    mount_empty_.Visibility(mounts_.empty()?Visibility::Visible:Visibility::Collapsed);
    mount_list_.Visibility(mounts_.empty()?Visibility::Collapsed:Visibility::Visible);
    mount_open_button_.IsEnabled(false);mount_eject_button_.IsEnabled(false);
}
void MainWindow::mount_page(){
    body_.Children().Append(label(tr(L"Mounted archives",L"挂载管理"),24));
    drive_choice_=identify(combo(tr(L"Drive letter",L"盘符"),{tr(L"Automatic",L"自动")}),L"DriveChoice");refresh_drive_choices();
    auto mount=button(tr(L"Mount archive",L"挂载存档"),[this]{try{auto p=pick(false,false,false,true);if(!p.empty())mount_path(p.front(),drive_choice_.SelectedIndex()>0?u16(unbox_value<hstring>(drive_choice_.SelectedItem())):std::u16string{});}catch(...){report(std::current_exception());}},L"MountOtherImage");accent(mount);mount.VerticalAlignment(VerticalAlignment::Bottom);
    mount_open_button_=button(tr(L"Open",L"打开"),[this]{auto i=mount_list_.SelectedIndex();if(i>=0&&static_cast<size_t>(i)<mounts_.size())try{open_in_explorer(mounts_[i]->drive()+u"\\");}catch(...){report(std::current_exception());}},L"OpenMountedImage");mount_open_button_.VerticalAlignment(VerticalAlignment::Bottom);
    mount_eject_button_=button(tr(L"Eject",L"弹出"),[this]{auto i=mount_list_.SelectedIndex();if(i<0||static_cast<size_t>(i)>=mounts_.size())return;auto m=mounts_[i];run([this,m](std::stop_token){m->unmount();return [this,m]{std::erase(mounts_,m);refresh_mounts();refresh_drive_choices();};},tr(L"Ejecting",L"正在弹出"),{},false);},L"UnmountImage");mount_eject_button_.VerticalAlignment(VerticalAlignment::Bottom);

    auto options=panel();options.Children().Append(identify(label(tr(L"New mount",L"新建挂载"),18),L"MountOptionsHeading"));
    options.Children().Append(label(tr(L"Choose an archive and a drive letter.",L"选择需要挂载的存档及盘符。")));
    options.Children().Append(field_action_row(drive_choice_,mount,false,300,132));
    auto mounted=panel();mounted.Children().Append(identify(label(tr(L"Active mounts",L"已挂载的存档"),18),L"MountedListHeading"));
    mount_empty_=identify(label(tr(L"No archives are mounted. Select Mount archive to choose a local archive.",L"当前没有已挂载的存档。请选择“挂载存档”选择本地存档。")),L"MountEmpty");mounted.Children().Append(mount_empty_);
    mount_list_=identify(ListView(),L"MountedList");mount_list_.MinHeight(72);mount_list_.MaxHeight(320);mount_list_.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    mount_list_.SelectionChanged([this](auto const&,auto const&){auto i=mount_list_.SelectedIndex();bool valid=i>=0&&static_cast<size_t>(i)<mounts_.size();mount_open_button_.IsEnabled(valid);mount_eject_button_.IsEnabled(valid);});
    mounted.Children().Append(mount_list_);
    mounted.Children().Append(command_grid({mount_open_button_,mount_eject_button_},2,110));
    body_.Children().Append(split_page(remote_card(options),remote_card(mounted)));refresh_mounts();
}
void MainWindow::unc_page(){auto children=body_.Children();children.Append(label(tr(L"UNC access",L"UNC 访问"),24));try{settings_=Settings::load();}catch(...){report(std::current_exception());}auto state=identify(label(agent_running()?tr(L"Running",L"运行中"):tr(L"Stopped",L"已停止")),L"UncStatus");
    children.Append(state);
    auto location=panel();location.Children().Append(identify(label(tr(L"Namespace and directories",L"命名空间与目录"),18),L"UncLocationHeading"));
    auto policy=panel();policy.Children().Append(identify(label(tr(L"Cache and startup",L"缓存与启动"),18),L"UncPolicyHeading"));
    if(!image_.empty()){try{auto unc=Settings::load().unc_path(image_);auto target=identify(box(tr(L"Current archive path",L"当前存档路径"),text(unc)),L"UncImagePath");target.IsReadOnly(true);location.Children().Append(target);std::vector<UIElement> links;links.push_back(button(tr(L"Copy UNC path",L"复制 UNC 路径"),[this,unc]{try{Windows::ApplicationModel::DataTransfer::DataPackage d;d.SetText(text(unc));Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(d);}catch(...){report(std::current_exception());}},L"CopyUnc"));links.push_back(button(tr(L"Open UNC",L"打开 UNC"),[this]{if(!image_.empty())open_image(image_,4);},L"OpenUnc"));location.Children().Append(command_grid(links,2,148));}catch(...){}}auto root=box(tr(L"Source directory",L"源目录"),text(settings_.root.u16string()));auto alias=box(tr(L"Share name",L"共享名称"),text(settings_.alias));auto idle=numeric(tr(L"Idle timeout (seconds)",L"空闲超时（秒）"),0,86400,settings_.idle_seconds);auto max=numeric(tr(L"Maximum idle archives",L"最大空闲存档数"),0,1024,settings_.max_idle_images);auto memory=numeric(tr(L"Cache per archive (MiB)",L"每个存档的缓存（MiB）"),0,4096,settings_.cache_mib);auto total_memory=numeric(tr(L"Total decoded-data cache (MiB)",L"解压数据缓存总容量（MiB）"),0,4096,settings_.total_cache_mib);auto drives=check(tr(L"Expose local and mapped drives",L"公开本地和映射的驱动器"),settings_.include_drives);auto login=check(tr(L"Start at login",L"登录时启动"),settings_.start_at_login);auto tray=identify(check(tr(L"Show notification area icon",L"显示通知区域图标"),settings_.show_tray_icon),L"UncTray");auto language=combo(tr(L"Language (restart application)",L"语言（重启应用后生效）"),{tr(L"System default",L"跟随系统"),L"English",L"简体中文"},settings_.language=="zh-CN"?2:settings_.language=="en-US"?1:0);auto browse_root=button(tr(L"Browse",L"浏览"),[this,root]{try{auto p=pick(true);if(!p.empty())root.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"BrowseUncRoot");location.Children().Append(field_action_row(root,browse_root,false,270));location.Children().Append(alias);
    auto alias_editor=panel();
    auto extra=std::make_shared<std::vector<LocalAlias>>(settings_.extra_shares);
    auto list=identify(ListView(),L"ExtraShareList");list.HorizontalContentAlignment(HorizontalAlignment::Stretch);alias_editor.Children().Append(list);
    auto refresh=[this,list,extra]{
        list.Items().Clear();
        for(auto const& item:*extra){
            ListViewItem row;row.MinHeight(60);row.Padding({12,6,12,6});row.HorizontalContentAlignment(HorizontalAlignment::Stretch);
            auto content=panel();content.Spacing(2);
            auto title=identify(label(text(item.name),14),L"ExtraShareAlias");title.TextWrapping(TextWrapping::NoWrap);title.TextTrimming(TextTrimming::CharacterEllipsis);
            auto path=identify(label(text(item.root.u16string()),12),L"ExtraShareLocation");path.TextWrapping(TextWrapping::NoWrap);path.TextTrimming(TextTrimming::CharacterEllipsis);
            content.Children().Append(title);content.Children().Append(path);row.Content(content);
            auto full=text(item.name+u"  ·  "+item.root.u16string());AutomationProperties::SetName(row,full);ToolTipService::SetToolTip(row,box_value(full));list.Items().Append(row);
        }
        list.Header(extra->empty()?box_value(tr(L"No additional aliases",L"尚无其他目录别名")):nullptr);
        list.Height(extra->empty()?48.0:std::clamp(12.0+64.0*extra->size(),76.0,260.0));
    };refresh();
    auto name=identify(box(tr(L"Alias",L"别名")),L"ExtraShareName");auto path=identify(box(tr(L"Directory",L"目录")),L"ExtraSharePath");
    alias_editor.Children().Append(name);
    auto browse_alias=button(tr(L"Browse",L"浏览"),[this,path]{try{auto p=pick(true);if(!p.empty())path.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"BrowseExtraShare");
    alias_editor.Children().Append(field_action_row(path,browse_alias,false,270));
    std::vector<UIElement> extra_actions;
    extra_actions.push_back(button(tr(L"Add alias",L"添加别名"),[this,extra,name,path,refresh,alias,root]{try{
        auto n=u16(name.Text());auto p=fs::path(u16(path.Text()));auto duplicate=[&](std::u16string_view other){WindowsNameLess less;return !less(other,n)&&!less(n,other);};
        if(n.empty()||n.size()>64||n.find_first_of(u"\\/:*\"?<>| ")!=std::u16string::npos||n==u"."||n==u".."||n.back()==u'.'||duplicate(u"UNC")||duplicate(u"mtp")||duplicate(u"adb")||duplicate(u"adb.r")||duplicate(u16(alias.Text()))||p.empty()||!p.is_absolute()||extra->size()>=64||std::any_of(extra->begin(),extra->end(),[&](auto const& item){return duplicate(item.name);}))throw std::invalid_argument("invalid or duplicate directory alias");
        extra->push_back({std::move(n),std::move(p)});name.Text(L"");path.Text(L"");refresh();status_.Text(tr(L"Directory alias added. Save and apply to activate it.",L"已添加目录别名，请保存并应用。"));
    }catch(...){report(std::current_exception());}},L"AddExtraShare"));
    extra_actions.push_back(button(tr(L"Remove alias",L"删除别名"),[extra,list,refresh]{auto i=list.SelectedIndex();if(i>=0&&static_cast<std::size_t>(i)<extra->size()){extra->erase(extra->begin()+i);refresh();}},L"RemoveExtraShare"));alias_editor.Children().Append(command_grid(extra_actions,2,132));
    auto alias_expander=identify(Expander(),L"ExtraShareEditor");alias_expander.Header(box_value(tr(L"Additional directory aliases",L"其他目录别名")));alias_expander.Content(alias_editor);alias_expander.HorizontalAlignment(HorizontalAlignment::Stretch);alias_expander.HorizontalContentAlignment(HorizontalAlignment::Stretch);location.Children().Append(alias_expander);
policy.Children().Append(remote_grid({idle,max,memory,total_memory},2,158));location.Children().Append(drives);policy.Children().Append(login);policy.Children().Append(tray);policy.Children().Append(language);children.Append(split_page(remote_card(location),remote_card(policy)));
    identify(root,L"UncRoot");identify(alias,L"UncAlias");identify(drives,L"UncDrives");identify(login,L"UncLogin");identify(language,L"LanguageChoice");std::vector<UIElement> row;row.push_back(button(tr(L"Save and apply",L"保存并应用"),[=,this]{try{auto s=Settings::load();s.root=fs::path(u16(root.Text()));s.alias=u16(alias.Text());s.idle_seconds=number(idle,86400);s.max_idle_images=number(max,1024);s.cache_mib=number(memory,4096);s.total_cache_mib=number(total_memory,4096);s.include_drives=checked(drives);s.start_at_login=checked(login);s.show_tray_icon=checked(tray);s.language=language.SelectedIndex()==2?"zh-CN":language.SelectedIndex()==1?"en-US":"system";s.extra_shares=*extra;run([this,s](std::stop_token){auto restart_error=save_and_restart_settings(s);return [this,s,restart_error]{settings_=s;navigate(3);if(restart_error){report(restart_error);status_.Text(tr(L"Settings saved. UNC service could not restart. ",L"设置已保存，但 UNC 服务未能重新启动。")+status_.Text());}};},tr(L"Applying settings",L"正在应用设置"),{},false);}catch(...){report(std::current_exception());}},L"ApplyUnc"));row.push_back(button(tr(L"Start",L"启动"),[this,state]{run([this,state](std::stop_token t){start_agent(t);return [this,state]{state.Text(tr(L"Running",L"运行中"));};},tr(L"Starting UNC agent",L"正在启动后台进程"));},L"StartUnc"));row.push_back(button(tr(L"Stop",L"停止"),[this,state]{run([this,state](std::stop_token t){stop_agent(t);return [this,state]{state.Text(tr(L"Stopped",L"已停止"));};},tr(L"Stopping UNC agent",L"正在停止后台进程"));},L"StopUnc"));accent(row.front().as<Button>());page_actions_.Children().Append(command_grid(row,3,150));children.Append(label(L"\\\\afr$\\path\\image.squashfs\n\\\\afr$\\UNC\\server\\share\\image.dwarfs\n\\\\afr$\\C\\image.erofs"));}
void MainWindow::device_page(){
    auto children=body_.Children();children.Append(label(tr(L"Connected devices",L"设备管理"),24));
    try{settings_=Settings::load();}catch(...){report(std::current_exception());}
    children.Append(label(tr(L"Browse portable devices and Android files through UNC paths. ADB uses the existing server; Root access requires authorization on the device.",L"通过 UNC 路径浏览便携设备及 Android 文件。ADB 使用现有的 ADB 服务，Root 访问需要在设备上授权。")));
    auto options=panel();options.Children().Append(identify(label(tr(L"Connection settings",L"连接设置"),18),L"DeviceOptionsHeading"));
    auto connected=panel();connected.Children().Append(identify(label(tr(L"Available devices",L"可用设备"),18),L"DeviceListHeading"));
    auto mtp=identify(check(tr(L"Enable MTP / PTP",L"启用 MTP / PTP"),settings_.enable_mtp),L"DeviceMtp");
    auto adb=identify(check(tr(L"Enable ADB",L"启用 ADB"),settings_.enable_adb),L"DeviceAdb");
    auto root=identify(check(tr(L"Enable ADB Root access (su)",L"启用 ADB Root 访问（su）"),settings_.enable_adb_root),L"DeviceAdbRoot");
    options.Children().Append(mtp);options.Children().Append(adb);options.Children().Append(root);
    auto port=identify(numeric(tr(L"Local ADB server port",L"本地 ADB 服务端口"),1,65535,settings_.adb_port),L"AdbPort");port.MaxWidth(280);port.HorizontalAlignment(HorizontalAlignment::Left);options.Children().Append(port);
    options.Children().Append(label(tr(L"Enable Root only when you need protected directories. Approve access on the Android device.",L"访问受保护的目录时才需要启用 Root，并在 Android 设备上授权。"),12));
    auto notification=identify(check(tr(L"Show archive opening progress",L"显示存档打开进度"),settings_.show_open_progress),L"OpenProgress");options.Children().Append(notification);
    options.Children().Append(label(tr(L"Save and apply changes before browsing devices.",L"修改连接设置后，请先保存并应用，再浏览设备。"),12));
    auto list=identify(ListView(),L"DeviceList");list.Height(80);list.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    auto paths=std::make_shared<std::vector<std::u16string>>();
    auto device_status=identify(label(tr(L"Refreshing devices",L"正在刷新设备"),12),L"DeviceStatus");connected.Children().Append(device_status);connected.Children().Append(list);
    auto refresh_button=action_button(tr(L"Refresh",L"刷新"),L"RefreshDevices");
    auto refresh=[this,list,paths,device_status,weak=make_weak(refresh_button)]{
        try{if(auto button=weak.get())refresh_devices(Settings::load(),list,paths,device_status,button);}
        catch(...){report(std::current_exception());}
    };
    refresh_button.Click([refresh](auto const&,auto const&){refresh();});
    auto shortcuts=panel();
    shortcuts.Children().Append(label(tr(L"Browse by connection type",L"按连接类型浏览"),16));
    std::vector<UIElement> root_actions;
    auto add_root_action=[this,&root_actions](std::u16string kind,hstring title,std::wstring_view id){
        auto path=u"\\\\afr$\\"+kind;
        auto action=button(title,[this,path]{
            run([path](std::stop_token token){start_agent(token);open_in_explorer(path);return std::function<void()>{};},tr(L"Opening device namespace",L"正在打开设备目录"));
        },id);
        action.IsEnabled(kind==u"mtp"?settings_.enable_mtp:kind==u"adb"?settings_.enable_adb:settings_.enable_adb_root);
        root_actions.push_back(action);
    };
    add_root_action(u"mtp",tr(L"Open MTP files",L"打开 MTP 文件"),L"OpenMtp");
    add_root_action(u"adb",tr(L"Open ADB files",L"打开 ADB 文件"),L"OpenAdb");
    add_root_action(u"adb.r",tr(L"Open ADB Root files",L"打开 ADB Root 文件"),L"OpenAdbRoot");
    shortcuts.Children().Append(command_grid(root_actions,3,164));
    children.Append(remote_card(shortcuts));
    children.Append(split_page(remote_card(connected),remote_card(options)));
    auto open_selected=button(tr(L"Open selected",L"打开选中设备"),[this,list,paths]{
        auto i=list.SelectedIndex();if(i<0||static_cast<std::size_t>(i)>=paths->size()||(*paths)[i].empty())return;auto path=(*paths)[i];
        run([path](std::stop_token token){start_agent(token);open_in_explorer(path);return std::function<void()>{};},tr(L"Opening device",L"正在打开设备"));
    },L"OpenDevice");open_selected.IsEnabled(false);
    list.SelectionChanged([paths,open_selected](IInspectable const& sender,SelectionChangedEventArgs const&){
        auto i=sender.as<ListView>().SelectedIndex();
        open_selected.IsEnabled(i>=0&&static_cast<std::size_t>(i)<paths->size()&&!(*paths)[i].empty());
    });
    auto save=button(tr(L"Save and apply",L"保存并应用"),[this,mtp,adb,root,port,notification]{
        try{auto settings=Settings::load();settings.enable_mtp=checked(mtp);settings.enable_adb=checked(adb);settings.enable_adb_root=checked(root);settings.adb_port=number(port,65535);if(!settings.adb_port)throw std::invalid_argument("invalid ADB server port");settings.show_open_progress=checked(notification);
            run([this,settings](std::stop_token){auto restart_error=save_and_restart_settings(settings);return [this,settings,restart_error]{settings_=settings;navigate(5);if(restart_error){report(restart_error);status_.Text(tr(L"Settings saved. UNC service could not restart. ",L"设置已保存，但 UNC 服务未能重新启动。")+status_.Text());}};},tr(L"Applying device settings",L"正在应用设备设置"),{},false);
        }catch(...){report(std::current_exception());}
    },L"ApplyDevices");accent(save);page_actions_.Children().Append(command_grid({refresh_button,open_selected,save},3,152));
    refresh();
}
fire_and_forget MainWindow::refresh_devices(Settings settings,ListView list,std::shared_ptr<std::vector<std::u16string>> paths,TextBlock state,Button refresh){
    auto lifetime=get_strong();
    if(closing_)co_return;
    device_stop_.request_stop();device_stop_=std::stop_source();
    auto token=device_stop_.get_token();auto revision=preview_revision_;auto chinese=chinese_;
    refresh.IsEnabled(false);list.Items().Clear();paths->clear();state.Text(tr(L"Enumerating devices",L"正在枚举设备"));
    apartment_context ui;
    struct Row{std::u16string title,description,path,diagnostic;};
    std::vector<Row> rows;
    std::exception_ptr error;
    co_await resume_background();
    try{
        auto query=[&](std::u16string kind){
            std::vector<Row> result;
            if(token.stop_requested())return result;
            auto title=kind==u"mtp"?std::u16string(u"MTP"):kind==u"adb"?std::u16string(u"ADB"):std::u16string(u"ADB Root");
            try{
                auto provider=make_device_provider(kind,settings);
                std::stop_callback cancel(token,[&]{provider->cancel();});
                auto devices=list_connected_devices(provider);
                if(devices.empty())result.push_back({title,chinese?u"未连接设备":u"No connected devices",u""});
                for(auto& d:devices){
                    auto path=u"\\\\afr$\\"+kind+u"\\"+d.component;
                    auto name=to_utf16(d.device.name.empty()?d.device.id:d.device.name);
                    const auto available=d.device.state=="device"||d.device.state=="online";
                    auto state=available?std::u16string(chinese?u"已连接":u"Connected"):
                        d.device.state=="unauthorized"?std::u16string(chinese?u"等待设备授权":u"Authorization required"):
                        d.device.state=="offline"?std::u16string(chinese?u"设备离线":u"Offline"):to_utf16(d.device.state);
                    if(available&&kind==u"adb.r")state+=chinese?u"（Root 访问需授权）":u" (Root authorization required)";
                    result.push_back({title+u"  ·  "+name,available?state+u"  |  "+path:state,available?path:std::u16string{},path});
                }
            }catch(const DeviceFailure& e){
                std::u16string message;
                switch(e.code()){
                case DeviceError::unavailable: message=kind==u"mtp"?(chinese?u"MTP 服务不可用，请检查设备连接。":u"MTP is unavailable. Check the device connection."):(chinese?u"ADB 服务不可用，请检查本地服务及端口。":u"ADB server unavailable. Check the local server and port.");break;
                case DeviceError::offline: message=chinese?u"设备已离线，请重新连接。":u"Device offline. Reconnect and refresh.";break;
                case DeviceError::permission: message=chinese?u"访问被拒绝，请在设备上授权。":u"Access denied. Approve access on the device.";break;
                case DeviceError::timeout: message=chinese?u"连接超时，请检查设备后刷新。":u"Connection timed out. Check the device and refresh.";break;
                default: message=chinese?u"无法读取设备列表，请检查连接后刷新。":u"Cannot read the device list. Check the connection and refresh.";break;
                }
                try{result.push_back({title,message,u"",to_utf16(e.what())});}
                catch(...){result.push_back({title,message,u"",u""});}
            }catch(const std::exception& e){
                auto message=chinese?u"无法枚举设备，请检查连接后刷新。":u"Cannot enumerate devices. Check the connection and refresh.";
                try{result.push_back({title,message,u"",to_utf16(e.what())});}
                catch(...){result.push_back({title,message,u"",u""});}
            }
            return result;
        };
        std::vector<std::future<std::vector<Row>>> requests;
        for(auto const& kind:enabled_device_shares(settings))requests.push_back(std::async(std::launch::async,query,kind));
        for(auto& request:requests){auto result=request.get();rows.insert(rows.end(),std::make_move_iterator(result.begin()),std::make_move_iterator(result.end()));}
    }catch(...){error=std::current_exception();}
    try{co_await ui;}catch(...){co_return;}
    if(closing_||page_!=5||revision!=preview_revision_||token.stop_requested())co_return;
    refresh.IsEnabled(true);
    if(error){state.Text(tr(L"Cannot enumerate devices",L"无法枚举设备"));report(error);co_return;}
    if(rows.empty())rows.push_back({u"",chinese?u"所有设备类型均已禁用":u"All device types are disabled",u""});
    std::size_t count=0;
    for(auto const& row:rows){
        ListViewItem item;item.MinHeight(60);item.Padding({10,8,10,8});
        auto line=panel();line.Spacing(3);
        if(!row.title.empty()){
            auto title=identify(label(text(row.title),16),L"DeviceRowName");title.TextWrapping(TextWrapping::NoWrap);title.TextTrimming(TextTrimming::CharacterEllipsis);
            ToolTipService::SetToolTip(title,box_value(text(row.title)));line.Children().Append(title);
        }
        auto description=identify(label(text(row.description),12),L"DeviceRowDetail");description.TextTrimming(TextTrimming::CharacterEllipsis);description.MaxLines(2);
        line.Children().Append(description);ToolTipService::SetToolTip(item,box_value(text(row.diagnostic.empty()?row.description:row.description+u"\n"+row.diagnostic)));
        item.HorizontalContentAlignment(HorizontalAlignment::Stretch);item.Content(line);
        AutomationProperties::SetName(item,text(row.title+u" "+row.description));
        if(row.path.empty())item.IsEnabled(false);else ++count;
        paths->push_back(row.path);list.Items().Append(item);
    }
    list.Height(std::clamp(8.0+68.0*rows.size(),80.0,320.0));
    state.Text(chinese_?text(std::to_string(count))+L" 个访问入口可用":text(std::to_string(count))+(count==1?L" access entry available":L" access entries available"));
}
void MainWindow::finish_remote_confirmation() noexcept{
    // Keep navigation blocked while restoring the selection. SelectionChanged
    // may be raised synchronously or later by the NavigationView.
    if(!closing_){
        try{
            if(page_>=0&&page_<=6&&nav_host_.SelectedItem()!=nav_items_[page_])
                nav_host_.SelectedItem(nav_items_[page_]);
            nav_host_.IsEnabled(!busy_);
        }catch(...){}
    }
    remote_confirmation_open_=false;
}

fire_and_forget MainWindow::confirm_remote_leave(int page){
    auto lifetime=get_strong();
    if(remote_confirmation_open_||closing_)co_return;
    remote_confirmation_open_=true;
    try{
        nav_host_.IsEnabled(false);
        ContentDialog dialog;identify(dialog,L"RemoteDiscardDialog");
        dialog.Title(box_value(tr(L"Discard unsaved changes?",L"放弃未保存的修改？")));
        dialog.Content(box_value(tr(L"Your edits to this connection have not been saved.",L"当前连接的修改尚未保存。")));
        dialog.PrimaryButtonText(tr(L"Discard changes",L"放弃修改"));
        dialog.CloseButtonText(tr(L"Keep editing",L"继续编辑"));
        dialog.DefaultButton(ContentDialogButton::Close);
        auto result=co_await show_window_dialog(LayoutRoot(),dialog,L"RemoteDiscardDialog");
        finish_remote_confirmation();
        if(result==ContentDialogResult::Primary&&!closing_){
            remote_dirty_={};
            if(page<0)Close();else navigate(page);
        }
    }catch(...){finish_remote_confirmation();report(std::current_exception());}
}

void MainWindow::apply_remote_profiles(std::vector<RemoteConnection> expected,std::vector<RemoteConnection> replacement,int selection){
    run([this,expected=std::move(expected),replacement=std::move(replacement),selection](std::stop_token stop){
        if(stop.stop_requested())throw std::runtime_error("operation cancelled");
        if(load_remote_connections()!=expected)throw std::runtime_error("Saved connections changed in another window; reopen the connection list");
        bool running=agent_running();
        // Finish the configuration update once the running service has stopped.
        // This keeps the persisted settings and the mounted namespace consistent.
        try{
            if(running)stop_agent();
            if(load_remote_connections()!=expected)throw std::runtime_error("Saved connections changed in another window; reopen the connection list");
            for(const auto& old:expected){
                auto identity=remote_recovery_identity(old);
                auto retained=std::any_of(replacement.begin(),replacement.end(),[&](const auto& p){return remote_recovery_identity(p)==identity;});
                if(!retained&&remote_has_pending_cache(old))
                    throw std::runtime_error("Resolve pending writes for "+old.name+" before changing its connection identity or removing it");
            }
            save_remote_connections(replacement);
        }catch(...){
            if(running)try{start_agent();}catch(...){}
            throw;
        }
        std::exception_ptr restart_error;
        if(running)try{start_agent();}catch(...){restart_error=std::current_exception();}
        return [this,selection,restart_error]{
            remote_dirty_={};remote_selection_=selection;navigate(6);
            if(restart_error)status_.Text(tr(L"Connection saved. UNC service could not restart; open the connection to retry.",L"连接已保存，但 UNC 服务未能重新启动。请打开连接以重试。"));
            else status_.Text(tr(L"Connections saved",L"连接已保存"));
        };
    },tr(L"Applying remote connection settings",L"正在应用远程连接设置"),{},false);
}

fire_and_forget MainWindow::confirm_remote_remove(std::vector<RemoteConnection> profiles,int index){
    auto lifetime=get_strong();
    if(remote_confirmation_open_||closing_||index<0||static_cast<std::size_t>(index)>=profiles.size())co_return;
    remote_confirmation_open_=true;
    try{
        nav_host_.IsEnabled(false);
        ContentDialog dialog;identify(dialog,L"RemoteRemoveDialog");
        dialog.Title(box_value(tr(L"Remove saved connection?",L"删除已保存的连接？")));
        auto details=panel();details.Children().Append(label(text(profiles.at(index).name),18));
        details.Children().Append(label(tr(L"Files on the server will remain unchanged. Resolve pending uploads before removing this connection.",L"服务器上的文件不会被删除。请先处理此连接中尚未上传的文件。")));
        dialog.Content(details);dialog.PrimaryButtonText(tr(L"Remove",L"删除"));dialog.CloseButtonText(tr(L"Cancel",L"取消"));
        dialog.DefaultButton(ContentDialogButton::Close);
        auto result=co_await show_window_dialog(LayoutRoot(),dialog,L"RemoteRemoveDialog");
        finish_remote_confirmation();
        if(result==ContentDialogResult::Primary&&!closing_){
            auto replacement=profiles;replacement.erase(replacement.begin()+index);
            auto selected=replacement.empty()?-1:std::min(index,static_cast<int>(replacement.size())-1);
            apply_remote_profiles(std::move(profiles),std::move(replacement),selected);
        }
    }catch(...){finish_remote_confirmation();report(std::current_exception());}
}

void MainWindow::remote_page(){
    auto children=body_.Children();
    children.Append(label(tr(L"Remote connections",L"远程连接"),24));
    children.Append(label(tr(L"Manage saved storage connections and open their files in File Explorer. Passwords and tokens are encrypted for this Windows user.",L"管理已保存的存储连接，并在资源管理器中访问文件。密码和令牌使用当前 Windows 用户的凭据加密。")));
    auto profiles=std::make_shared<std::vector<RemoteConnection>>(load_remote_connections());
    auto new_button=button(tr(L"New connection",L"新建连接"),[this,profiles]{try{remote_editor(*profiles,-1);}catch(...){report(std::current_exception());}},L"RemoteNew");accent(new_button);
    auto open_read_root=button(tr(L"Open read-only root",L"打开只读根目录"),[this]{
        run([](std::stop_token stop){start_agent(stop);open_in_explorer(u"\\\\afr$\\root");return std::function<void()>{};},tr(L"Opening read-only namespace",L"正在打开只读目录"));
    },L"RemoteOpenReadRoot");
    auto open_write_root=button(tr(L"Open writable root",L"打开可写根目录"),[this]{
        run([](std::stop_token stop){start_agent(stop);open_in_explorer(u"\\\\afw$\\root");return std::function<void()>{};},tr(L"Opening writable namespace",L"正在打开可写目录"));
    },L"RemoteOpenWriteRoot");
    page_actions_.Orientation(Orientation::Vertical);
    page_actions_.Children().Append(command_grid({new_button,open_read_root,open_write_root},3,180));
    auto saved=panel();saved.Children().Append(identify(label(tr(L"Saved connections",L"已保存的连接"),18),L"RemoteListHeading"));
    auto list=identify(ListView(),L"RemoteConnections");
    list.SelectionMode(ListViewSelectionMode::Single);list.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    list.Height(std::clamp(static_cast<double>(profiles->size())*64.0,72.0,240.0));
    for(auto const& p:*profiles){
        ListViewItem item;item.MinHeight(60);item.Padding({12,8,12,8});auto line=panel();line.Spacing(3);
        auto title=identify(label(text(p.name),16),L"RemoteConnectionName");title.TextTrimming(TextTrimming::CharacterEllipsis);title.TextWrapping(TextWrapping::NoWrap);ToolTipService::SetToolTip(title,box_value(text(p.name)));
        auto subtitle=identify(label(remote_protocol_title(p.protocol)+L"  |  "+text(p.endpoint),12),L"RemoteConnectionEndpoint");
        subtitle.TextWrapping(TextWrapping::NoWrap);subtitle.TextTrimming(TextTrimming::CharacterEllipsis);ToolTipService::SetToolTip(subtitle,box_value(subtitle.Text()));
        line.Children().Append(title);line.Children().Append(subtitle);item.Content(line);
        AutomationProperties::SetName(item,text(p.name)+L" — "+remote_protocol_title(p.protocol));
        AutomationProperties::SetAutomationId(item,L"RemoteConnectionItem:"+remote_protocol_title(p.protocol)+L":"+text(p.name));
        AutomationProperties::SetName(title,text(p.name));
        item.HorizontalContentAlignment(HorizontalAlignment::Stretch);list.Items().Append(item);
    }
    if(profiles->empty()){
        saved.Children().Append(label(tr(L"No saved connections. Create a connection to WebDAV, S3, FTP, FTPS, SFTP or SCP.",L"尚未保存连接。可以新建 WebDAV、S3、FTP、FTPS、SFTP 或 SCP 连接。")));
        list.Visibility(Visibility::Collapsed);
    }
    saved.Children().Append(list);
    auto details=panel();auto title=identify(label(L"",18),L"RemoteSelectedName");
    auto subtitle=identify(label(L""),L"RemoteSelectedDetails");
    details.Children().Append(title);details.Children().Append(subtitle);
    auto path=identify(box(tr(L"UNC path",L"UNC 路径")),L"RemoteUncPath");path.IsReadOnly(true);details.Children().Append(path);
    auto summary=identify(label(L""),L"RemoteCacheSummary");
    auto weak_list=make_weak(list);
    auto selected=[profiles,weak_list]()->int{
        if(auto l=weak_list.get()){auto i=l.SelectedIndex();if(i>=0&&static_cast<std::size_t>(i)<profiles->size())return i;}
        return -1;
    };
    auto open=button(tr(L"Open in Explorer",L"在资源管理器中打开"),[this,profiles,selected]{
        try{auto i=selected();if(i<0)return;auto unc=remote_unc(profiles->at(i));
            run([unc](std::stop_token stop){start_agent(stop);open_in_explorer(unc);return std::function<void()>{};},tr(L"Opening connection",L"正在打开远程连接"));
        }catch(...){report(std::current_exception());}
    },L"RemoteOpen");accent(open);
    auto edit=button(tr(L"Edit connection",L"编辑连接"),[this,profiles,selected]{
        try{auto i=selected();if(i>=0)remote_editor(*profiles,i);}catch(...){report(std::current_exception());}
    },L"RemoteEdit");
    auto copy_path=button(tr(L"Copy UNC path",L"复制 UNC 路径"),[this,profiles,selected]{
        try{auto i=selected();if(i<0)return;Windows::ApplicationModel::DataTransfer::DataPackage data;
            data.SetText(text(remote_unc(profiles->at(i))));Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(data);
            status_.Text(tr(L"UNC path copied",L"已复制 UNC 路径"));
        }catch(...){report(std::current_exception());}
    },L"RemoteCopyPath");
    auto remove=button(tr(L"Remove connection",L"删除连接"),[this,profiles,selected]{
        auto i=selected();if(i>=0)confirm_remote_remove(*profiles,i);
    },L"RemoteRemove");
    details.Children().Append(command_grid({open,edit,copy_path,remove},2,168));
    details.Children().Append(summary);
    auto maintenance=panel();maintenance.Children().Append(label(tr(L"Paths are relative to the selected connection. Use a leading slash, for example /documents/report.txt.",L"以下路径均相对于选中的连接，请以斜杠开头，例如 /documents/report.txt。")));
    auto copy_group=panel();
    auto copy_from=identify(box(tr(L"Source path",L"源路径")),L"RemoteCopySource");
    auto copy_to=identify(box(tr(L"Destination path",L"目标路径")),L"RemoteCopyTarget");
    auto copy=button(tr(L"Copy on server",L"在服务器上复制"),[this,profiles,selected,copy_from,copy_to]{
        try{auto i=selected();if(i<0)return;auto p=profiles->at(i);auto from=to_utf8(u16(copy_from.Text())),to=to_utf8(u16(copy_to.Text()));
            validate_remote_path(from);validate_remote_path(to);
            run([p,from,to](std::stop_token){copy_remote_file(remote_protocol_name(p.protocol),p.name,from,to);return std::function<void()>{};},tr(L"Copying on remote server",L"正在服务器上复制文件"),{},false);
        }catch(...){report(std::current_exception());}
    },L"RemoteServerCopy");
    copy_group.Children().Append(label(tr(L"Server-side copy",L"服务器端复制"),16));
    copy_group.Children().Append(remote_grid({copy_from,copy_to}));copy_group.Children().Append(copy);maintenance.Children().Append(copy_group);
    auto retry_path=identify(box(tr(L"Pending file path",L"待上传文件路径")),L"RemoteRetryPath");
    auto retry=button(tr(L"Retry pending upload",L"重试待上传文件"),[this,profiles,selected,retry_path]{
        try{auto i=selected();if(i<0)return;auto p=profiles->at(i);auto path=to_utf8(u16(retry_path.Text()));validate_remote_path(path);
            run([p,path](std::stop_token){recover_remote_file(remote_protocol_name(p.protocol),p.name,path);return std::function<void()>{};},tr(L"Recovering pending upload",L"正在恢复待上传文件"),{},false);
        }catch(...){report(std::current_exception());}
    },L"RemoteRetry");
    auto recovery=button(tr(L"Open local write cache",L"打开本地写入缓存"),[this,profiles,selected]{
        try{auto i=selected();if(i<0)return;auto p=profiles->at(i);
            auto dir=settings_directory()/L"remote-cache"/fs::path(to_utf16(remote_protocol_name(p.protocol)))/fs::path(to_utf16(p.name));
            fs::create_directories(dir);open_in_explorer(dir.u16string());
        }catch(...){report(std::current_exception());}
    },L"RemoteRecovery");
    maintenance.Children().Append(retry_path);maintenance.Children().Append(command_grid({retry,recovery},2,180));
    Expander advanced;identify(advanced,L"RemoteMaintenance");advanced.Header(box_value(tr(L"Maintenance and recovery",L"维护与恢复")));
    advanced.HorizontalAlignment(HorizontalAlignment::Stretch);advanced.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    advanced.Content(maintenance);details.Children().Append(advanced);
    auto card=remote_card(details);
    auto empty=panel();empty.Children().Append(label(tr(L"Connection details",L"连接详情"),18));
    empty.Children().Append(identify(label(tr(L"Select a saved connection or create a new one to access remote files.",L"选择已保存的连接，或新建连接以访问远程文件。")),L"RemoteEmptyDetails"));
    auto empty_card=remote_card(empty);auto right=panel();right.Children().Append(card);right.Children().Append(empty_card);
    children.Append(split_page(remote_card(saved),right));
    auto refresh=[this,profiles,card,empty_card,title,subtitle,path,summary,copy_group,copy,retry,copy_from,copy_to,retry_path,advanced](int i){
        remote_selection_=i;
        bool valid=i>=0&&static_cast<std::size_t>(i)<profiles->size();
        card.Visibility(valid?Visibility::Visible:Visibility::Collapsed);
        empty_card.Visibility(valid?Visibility::Collapsed:Visibility::Visible);
        if(!valid)return;
        auto const& p=profiles->at(i);
        title.Text(text(p.name));AutomationProperties::SetName(title,text(p.name));subtitle.Text(remote_protocol_title(p.protocol)+L"  |  "+text(p.endpoint)+L"\n"+text(p.root));
        path.Text(text(remote_unc(p)));
        auto write=p.read_only?tr(L"Read only",L"只读"):p.cache_mode=="direct"?tr(L"Direct",L"直接"):p.cache_mode=="writeback"?tr(L"Write back",L"写回"):tr(L"Automatic",L"自动");
        auto write_size=p.read_only||p.cache_mode=="direct"?tr(L"Off",L"禁用"):text(std::to_string(p.cache_mib)+" MiB");
        auto detail=tr(L"Write policy: ",L"写入策略：")+write+tr(L"  |  Write cache: ",L"  |  写入缓存：")+write_size+
            tr(L"\nRead cache: ",L"\n读取缓存：")+text(std::to_string(p.read_cache_mib)+" MiB")+tr(L"  |  Metadata: ",L"  |  元数据有效期：")+text(std::to_string(p.metadata_seconds))+tr(L" s",L" 秒");
        if(p.protocol==RemoteProtocol::s3)summary.Text(detail+
            tr(L"\nS3 addressing: ",L"\nS3 地址形式：")+
            (p.s3_virtual_host?tr(L"Virtual-hosted style",L"虚拟主机形式"):tr(L"Path style",L"路径形式"))+
            tr(L"  |  Signing region: ",L"  |  签名区域：")+
            (p.region.empty()?tr(L"Compatibility default (us-east-1)",L"兼容默认值（us-east-1）"):text(p.region))+
            tr(L"  |  Multipart: ",L"  |  分块上传：")+text(std::to_string(p.s3_multipart_threshold_mib)+" MiB / "+std::to_string(p.s3_part_mib)+" MiB"));
        else summary.Text(detail);
        bool server_copy=p.protocol==RemoteProtocol::dav||p.protocol==RemoteProtocol::s3||p.protocol==RemoteProtocol::sftp||p.protocol==RemoteProtocol::scp;
        copy_group.Visibility(server_copy&&!p.read_only?Visibility::Visible:Visibility::Collapsed);
        copy.IsEnabled(!p.read_only);retry.IsEnabled(!p.read_only);retry_path.IsEnabled(!p.read_only);
        copy_from.Text(L"");copy_to.Text(L"");retry_path.Text(L"");advanced.IsExpanded(false);
    };
    list.SelectionChanged([refresh](IInspectable const& sender,SelectionChangedEventArgs const&){refresh(sender.as<ListView>().SelectedIndex());});
    if(!profiles->empty()){
        const auto selection=remote_selection_>=0&&static_cast<std::size_t>(remote_selection_)<profiles->size()?remote_selection_:0;
        list.SelectedIndex(selection);refresh(list.SelectedIndex());
    }else refresh(-1);
}

void MainWindow::remote_editor(std::vector<RemoteConnection> profiles,int index){
    remote_dirty_={};body_.Children().Clear();page_actions_.Children().Clear();
    page_actions_.Orientation(Orientation::Vertical);scroll_.ChangeView(nullptr,0.0,nullptr,true);
    auto children=body_.Children();
    status_.Text(tr(L"Ready",L"就绪"));
    const bool existing=index>=0;
    auto initial=existing?profiles.at(static_cast<std::size_t>(index)):RemoteConnection{};
    children.Append(label(existing?tr(L"Edit connection",L"编辑连接"):tr(L"New connection",L"新建连接"),24));
    children.Append(label(tr(L"Configure the storage endpoint, authentication and caches for this connection. Test the connection before saving if needed.",L"配置此连接的服务器地址、身份验证和缓存。保存前可以测试连接。")));
    auto name=identify(box(tr(L"Connection name",L"连接名称"),text(initial.name)),L"RemoteName");name.PlaceholderText(tr(L"e.g. Work storage",L"例如：工作存储"));
    auto protocol=identify(combo(tr(L"Protocol",L"协议"),{L"WebDAV",L"S3",L"FTP",L"FTPS",L"SFTP",L"SCP"},static_cast<int>(initial.protocol)),L"RemoteProtocol");
    protocol.IsEnabled(!existing);
    auto endpoint=identify(box(L"",text(initial.endpoint)),L"RemoteEndpoint");
    auto root=identify(box(L"",text(initial.root)),L"RemoteRoot");
    auto user=identify(box(L"",text(initial.username)),L"RemoteUser");
    PasswordBox secret;field_layout(secret);identify(secret,L"RemoteSecret");secret.Password(text(initial.secret));
    PasswordBox session;field_header(session,tr(L"Session token (optional)",L"会话令牌（可选）"));field_layout(session);identify(session,L"RemoteSessionToken");session.Password(text(initial.session_token));
    auto bucket=identify(box(tr(L"Bucket",L"存储桶"),text(initial.bucket)),L"RemoteBucket");bucket.PlaceholderText(L"my-bucket");
    auto region=identify(box(tr(L"Signing region (optional)",L"签名区域（可选）"),text(initial.region)),L"RemoteRegion");
    region.PlaceholderText(tr(L"Leave blank",L"可留空"));
    auto addressing=identify(combo(tr(L"S3 addressing",L"S3 地址形式"),
        {tr(L"Path style (endpoint/bucket)",L"路径形式（endpoint/bucket）"),tr(L"Virtual-hosted style (bucket.endpoint)",L"虚拟主机形式（bucket.endpoint）")},
        initial.s3_virtual_host?1:0),L"RemoteS3Addressing");
    auto multipart_threshold=identify(numeric(tr(L"Multipart threshold (MiB)",L"分块上传阈值（MiB）"),5,5120,initial.s3_multipart_threshold_mib),L"RemoteS3MultipartThresholdMiB");
    auto multipart_part=identify(numeric(tr(L"Preferred part size (MiB)",L"首选分块大小（MiB）"),5,5120,initial.s3_part_mib),L"RemoteS3PartMiB");
    auto fingerprint=identify(box(tr(L"Host fingerprint (SHA256:…)",L"主机指纹（SHA256:…）"),text(initial.host_key)),L"RemoteHostKey");
    auto key=identify(box(tr(L"Private key file (optional)",L"私钥文件（可选）"),text(initial.private_key)),L"RemotePrivateKey");
    auto shell_root=identify(box(tr(L"SSH command root mapping (optional)",L"SSH 命令根目录映射（可选）"),text(initial.shell_root)),L"RemoteShellRoot");
    auto ssh=identify(check(tr(L"Use SSH for server-side file operations",L"通过 SSH 执行服务器端文件操作"),initial.ssh_helper),L"RemoteSshHelper");
    auto sudo=identify(check(tr(L"Use non-interactive sudo (requires server permission)",L"使用非交互式 sudo（需要服务器授权）"),initial.sudo),L"RemoteSudo");
    auto ca=identify(box(tr(L"TLS CA certificate file (optional)",L"TLS CA 证书文件（可选）"),text(initial.ca_file)),L"RemoteCaFile");
    auto partial=identify(check(tr(L"Enable server-specific partial PUT",L"启用服务器特有的部分 PUT"),initial.partial_put),L"RemotePartialPut");
    auto allow_redirect=identify(check(tr(L"Allow cross-origin redirects",L"允许跨源重定向"),initial.allow_cross_origin_redirects),L"RemoteCrossOriginRedirects");
    auto implicit_tls=identify(check(tr(L"Use implicit TLS",L"使用隐式 TLS"),initial.implicit_tls),L"RemoteImplicitTls");
    auto readonly=identify(check(tr(L"Read-only connection",L"只读连接"),initial.read_only),L"RemoteReadOnly");
    auto mode=identify(combo(tr(L"Write policy",L"写入策略"),{tr(L"Automatic",L"自动"),tr(L"Write back",L"写回"),tr(L"Direct",L"直接")},initial.cache_mode=="writeback"?1:initial.cache_mode=="direct"?2:0),L"RemoteCacheMode");
    auto cache=identify(numeric(tr(L"Write cache (MiB)",L"写入缓存（MiB）"),0,32768,initial.cache_mib),L"RemoteCacheMiB");
    auto read_cache=identify(numeric(tr(L"Read cache (MiB)",L"读取缓存（MiB）"),0,1024,initial.read_cache_mib),L"RemoteReadCacheMiB");
    auto ttl=identify(numeric(tr(L"Metadata lifetime (s)",L"元数据有效期（秒）"),0,3600,initial.metadata_seconds),L"RemoteMetadataSeconds");
    auto timeout=identify(numeric(tr(L"Request timeout (s)",L"请求超时（秒）"),1,3600,initial.timeout_seconds),L"RemoteTimeoutSeconds");
    auto read=[=]{
        RemoteConnection p;
        p.name=to_utf8(u16(name.Text()));p.protocol=static_cast<RemoteProtocol>(protocol.SelectedIndex());p.endpoint=to_utf8(u16(endpoint.Text()));
        p.root=normalized_remote_root(to_utf8(u16(root.Text())),p.protocol==RemoteProtocol::s3);
        p.username=to_utf8(u16(user.Text()));p.secret=to_utf8(u16(secret.Password()));
        if(p.protocol==RemoteProtocol::s3){
            p.bucket=to_utf8(u16(bucket.Text()));p.region=to_utf8(u16(region.Text()));p.session_token=to_utf8(u16(session.Password()));
            p.s3_virtual_host=addressing.SelectedIndex()==1;
            p.s3_multipart_threshold_mib=number(multipart_threshold,5120);p.s3_part_mib=number(multipart_part,5120);
        }
        if(p.protocol==RemoteProtocol::sftp||p.protocol==RemoteProtocol::scp){
            p.host_key=to_utf8(u16(fingerprint.Text()));p.private_key=to_utf8(u16(key.Text()));
            p.ssh_helper=p.protocol==RemoteProtocol::scp||checked(ssh);p.sudo=p.protocol==RemoteProtocol::scp&&checked(sudo);
            if(p.ssh_helper)p.shell_root=to_utf8(u16(shell_root.Text()));
        }
        if(p.protocol==RemoteProtocol::dav||p.protocol==RemoteProtocol::s3||p.protocol==RemoteProtocol::ftps)p.ca_file=to_utf8(u16(ca.Text()));
        if(p.protocol==RemoteProtocol::dav||p.protocol==RemoteProtocol::s3)p.allow_cross_origin_redirects=checked(allow_redirect);
        p.partial_put=p.protocol==RemoteProtocol::dav&&checked(partial);p.implicit_tls=p.protocol==RemoteProtocol::ftps&&checked(implicit_tls);
        p.read_only=checked(readonly);p.cache_mode=mode.SelectedIndex()==1?"writeback":mode.SelectedIndex()==2?"direct":"auto";
        p.cache_mib=number(cache,32768);p.read_cache_mib=number(read_cache,1024);p.metadata_seconds=number(ttl,3600);p.timeout_seconds=number(timeout,3600);return p;
    };
    auto saved=std::make_shared<std::vector<RemoteConnection>>(std::move(profiles));
    auto validate=[this,read,saved,index]()->hstring{
        try{
            auto p=read();
            if(p.name.empty())return tr(L"Enter a connection name.",L"请输入连接名称。");
            if(p.endpoint.empty())return tr(L"Enter the server address.",L"请输入服务器地址。");
            if(p.protocol==RemoteProtocol::s3&&p.bucket.empty())return tr(L"Enter the S3 bucket.",L"请输入 S3 存储桶。");
            if(p.protocol==RemoteProtocol::s3&&((p.username.empty()!=p.secret.empty())||(!p.session_token.empty()&&p.username.empty())))return tr(L"Enter both the S3 access key ID and secret access key.",L"请同时填写 S3 访问密钥 ID 和秘密访问密钥。");
            if((p.protocol==RemoteProtocol::sftp||p.protocol==RemoteProtocol::scp)&&(p.username.empty()||p.host_key.empty()))
                return tr(L"Enter a username and a verified SSH host fingerprint.",L"请输入用户名及已核验的 SSH 主机指纹。");
            validate_remote_connection(p);auto n=to_utf16(p.name);
            if(encode_windows_name(p.name)!=n)return tr(L"Choose a name valid in Windows file paths.",L"请输入符合 Windows 文件路径命名规则的连接名称。");
            WindowsNameLess less;
            for(std::size_t i=0;i<saved->size();++i){
                if(index>=0&&i==static_cast<std::size_t>(index))continue;
                auto const& other=saved->at(i);if(other.protocol!=p.protocol)continue;
                auto candidate=to_utf16(other.name);
                if(!less(n,candidate)&&!less(candidate,n))return tr(L"A connection with this name already exists for this protocol.",L"此协议下已存在同名连接。");
            }
            if(index<0&&saved->size()>=256)return tr(L"The maximum of 256 connections has been reached.",L"已达到 256 个连接的数量上限。");
            return L"";
        }catch(const std::exception& e){return text(e.what());}
        catch(...){return tr(L"Check the connection settings.",L"请检查连接设置。");}
    };
    auto test_status=identify(label(tr(L"Connection not tested",L"尚未测试连接"),12),L"RemoteTestStatus");
    auto validation=identify(label(L"",12),L"RemoteValidation");validation.Visibility(Visibility::Collapsed);
    auto general=panel();general.Children().Append(identify(label(tr(L"Connection",L"连接"),18),L"RemoteGeneralHeading"));
    general.Children().Append(test_status);
    general.Children().Append(validation);
    general.Children().Append(remote_grid({name,protocol}));general.Children().Append(endpoint);
    auto s3_fields=panel();s3_fields.Children().Append(remote_grid({bucket,region}));
    s3_fields.Children().Append(identify(label(tr(L"Leave the signing region blank to use us-east-1 for SigV4 compatibility.",L"签名区域留空时，使用 us-east-1 进行 SigV4 兼容签名。"),12),L"RemoteRegionHint"));
    s3_fields.Children().Append(addressing);s3_fields.Children().Append(remote_grid({multipart_threshold,multipart_part}));
    s3_fields.Children().Append(label(tr(
        L"Path style is recommended for third-party S3 services. Multipart upload uses the configured threshold and preferred part size; very large objects automatically use larger parts to stay within the S3 10,000-part limit.",
        L"第三方 S3 服务建议使用路径形式。达到设定阈值后采用 S3 分块上传。程序优先采用设定的分块大小；对于超大对象，会自动增大分块大小，确保分块数量不超过 10,000 个。")));
    auto aws_endpoint=button(tr(L"Use AWS regional endpoint",L"使用 AWS 区域地址"),[this,endpoint,region]{
        auto r=to_utf8(u16(region.Text()));
        if(r.empty()||r.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-")!=r.npos){status_.Text(tr(L"Enter a valid AWS region first.",L"请先输入有效的 AWS 区域。"));return;}
        endpoint.Text(text("https://s3."+r+(r.starts_with("cn-")?".amazonaws.com.cn":".amazonaws.com")));
    },L"RemoteAwsEndpoint");
    s3_fields.Children().Append(aws_endpoint);general.Children().Append(s3_fields);general.Children().Append(root);
    auto unc=identify(label(L""),L"RemoteUncPreview");general.Children().Append(unc);
    auto credentials=panel();credentials.Children().Append(identify(label(tr(L"Authentication",L"身份验证"),18),L"RemoteAuthHeading"));credentials.Children().Append(remote_grid({user,secret}));
    credentials.Children().Append(session);
    auto redirect_fields=panel();redirect_fields.Children().Append(allow_redirect);
    redirect_fields.Children().Append(label(tr(L"Redirects can resend credentials and upload data to another host, port or scheme. Disable this option to keep requests on the configured origin.",L"重定向可能将凭据及上传数据重新发送到其他主机、端口或协议。取消勾选可将请求限制在配置的源站。"),12));
    credentials.Children().Append(redirect_fields);
    auto ssh_fields=panel();
    auto probe=button(tr(L"Read host fingerprint",L"读取主机指纹"),[this,read,fingerprint]{
        try{auto p=read();run([p,fingerprint,this](std::stop_token){auto value=probe_ssh_host_key(p);return [this,fingerprint,value]{fingerprint.Text(text(value));status_.Text(tr(L"Compare the fingerprint with a trusted server record before saving.",L"保存前，请与可信的服务器主机指纹记录核对。"));};},tr(L"Reading SSH host key",L"正在读取 SSH 主机密钥"),{},false);}
        catch(...){report(std::current_exception());}
    },L"RemoteProbeKey");
    ssh_fields.Children().Append(field_action_row(fingerprint,probe,false,350));
    auto pick_key=button(tr(L"Browse private key",L"选择私钥"),[this,key]{try{auto p=pick(false);if(!p.empty())key.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"RemoteBrowseKey");
    ssh_fields.Children().Append(field_action_row(key,pick_key,false,320));credentials.Children().Append(ssh_fields);
    auto cache_fields=panel();cache_fields.Children().Append(label(tr(L"Cache and file access",L"缓存与文件访问"),18));cache_fields.Children().Append(readonly);
    cache_fields.Children().Append(remote_grid({mode,cache}));cache_fields.Children().Append(remote_grid({read_cache,ttl}));
    auto policy_note=label(L"");identify(policy_note,L"RemoteCacheHint");cache_fields.Children().Append(policy_note);
    cache_fields.Children().Append(label(tr(L"Read cache and metadata lifetime can be set to 0 to disable caching. Limits apply only to this connection.",L"读取缓存容量或元数据有效期设为 0 时禁用对应缓存。所有限制均仅适用于当前连接。")));
    auto connection_options=panel();connection_options.Children().Append(remote_card(credentials));connection_options.Children().Append(remote_card(cache_fields));
    children.Append(split_page(remote_card(general),connection_options,600,1.0));
    auto options=panel();timeout.MaxWidth(280);timeout.HorizontalAlignment(HorizontalAlignment::Left);options.Children().Append(timeout);
    auto tls_fields=panel();
    auto pick_ca=button(tr(L"Browse CA certificate",L"选择 CA 证书"),[this,ca]{try{auto p=pick(false);if(!p.empty())ca.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"RemoteBrowseCa");
    tls_fields.Children().Append(field_action_row(ca,pick_ca,false,340));
    options.Children().Append(tls_fields);options.Children().Append(partial);options.Children().Append(implicit_tls);
    auto ssh_options=panel();ssh_options.Children().Append(ssh);ssh_options.Children().Append(shell_root);ssh_options.Children().Append(sudo);options.Children().Append(ssh_options);
    Expander advanced;identify(advanced,L"RemoteAdvanced");advanced.Header(box_value(tr(L"Advanced connection options",L"高级连接选项")));
    advanced.HorizontalAlignment(HorizontalAlignment::Stretch);advanced.HorizontalContentAlignment(HorizontalAlignment::Stretch);advanced.Content(options);children.Append(advanced);
    children.Append(label(tr(L"Saving applies the settings to the UNC namespace. A running UNC service will briefly restart; pending write data is retained.",L"保存后将应用到 UNC 文件系统。正在运行的 UNC 服务会短暂重启，待上传的写入数据将保留。")));
    auto tested_profile=std::make_shared<std::optional<RemoteConnection>>();
    auto save=button(tr(L"Save and apply",L"保存并应用"),[this,read,saved,index,validate]{
        try{auto error=validate();if(!error.empty()){status_.Text(error);return;}auto p=read();auto replacement=*saved;
            int selection=index;if(index<0){selection=static_cast<int>(replacement.size());replacement.push_back(std::move(p));}else replacement.at(index)=std::move(p);
            apply_remote_profiles(*saved,std::move(replacement),selection);
        }catch(...){report(std::current_exception());}
    },L"RemoteSave");accent(save);
    auto test=button(tr(L"Test connection",L"测试连接"),[this,read,validate,test_status,tested_profile]{
        try{auto error=validate();if(!error.empty()){status_.Text(error);test_status.Text(error);scroll_.ChangeView(nullptr,0.0,nullptr,true);return;}auto p=read();*tested_profile=p;test_status.Text(tr(L"Testing directory access…",L"正在测试目录访问…"));scroll_.ChangeView(nullptr,0.0,nullptr,true);
            run([this,p,test_status](std::stop_token stop){
                auto cancelled=[this,test_status]{
                    status_.Text(tr(L"Connection test cancelled",L"已取消连接测试"));
                    test_status.Text(status_.Text());
                };
                try{
                    auto transport=make_remote_transport(p);auto entries=transport->list("/");
                    if(stop.stop_requested())return std::function<void()>(cancelled);
                    auto count=entries.size();
                    return std::function<void()>([this,test_status,count]{
                        test_status.Text(tr(L"Connection successful. Entries listed: ",L"连接成功。已列出 ")+text(std::to_string(count))+tr(L". Write permission was not tested.",L" 个目录项。尚未测试写入权限。"));
                        scroll_.ChangeView(nullptr,0.0,nullptr,true);
                    });
                }catch(...){
                    if(stop.stop_requested())return std::function<void()>(cancelled);
                    throw;
                }
            },tr(L"Testing remote connection",L"正在测试远程连接"),[this,test_status,p](std::exception_ptr error){
                report(error);
                auto detail=status_.Text();hstring message;
                try{std::rethrow_exception(error);}
                catch(const RemoteFailure& e){
                    switch(e.code()){
                    case RemoteError::permission:
                        message=p.protocol==RemoteProtocol::s3?
                            tr(L"S3 access denied. Check the access key, signing region, bucket permissions and addressing style.",L"S3 访问被拒绝，请检查访问密钥、签名区域、存储桶权限和地址形式。"):
                            tr(L"Access denied. Check credentials and directory permissions.",L"访问被拒绝，请检查凭据和目录访问权限。");
                        break;
                    case RemoteError::missing:message=tr(L"The bucket or remote directory could not be found.",L"找不到存储桶或远程目录。");break;
                    case RemoteError::timeout:message=tr(L"The connection test timed out.",L"连接测试超时。");break;
                    case RemoteError::offline:message=tr(L"Unable to connect to the server.",L"无法连接服务器。");break;
                    default:message=tr(L"Connection test failed.",L"连接测试失败。");break;
                    }
                }catch(...){message=tr(L"Connection test failed.",L"连接测试失败。");}
                test_status.Text(message+L" "+detail);scroll_.ChangeView(nullptr,0.0,nullptr,true);
            });
        }catch(...){report(std::current_exception());test_status.Text(status_.Text());}
    },L"RemoteTest");
    auto cancel=button(tr(L"Cancel edit",L"取消编辑"),[this]{navigate(6);},L"RemoteCancel");
    page_actions_.Children().Append(command_grid({save,test,cancel},3,156));page_actions_host_.Visibility(Visibility::Visible);
    auto update=std::make_shared<std::function<void()>>();
    *update=[=,this]{
        const auto p=static_cast<RemoteProtocol>(protocol.SelectedIndex());
        const bool s3=p==RemoteProtocol::s3,ssh_protocol=p==RemoteProtocol::sftp||p==RemoteProtocol::scp;
        const bool web=p==RemoteProtocol::dav||s3;
        s3_fields.Visibility(s3?Visibility::Visible:Visibility::Collapsed);session.Visibility(s3?Visibility::Visible:Visibility::Collapsed);
        redirect_fields.Visibility(web?Visibility::Visible:Visibility::Collapsed);
        ssh_fields.Visibility(ssh_protocol?Visibility::Visible:Visibility::Collapsed);ssh_options.Visibility(ssh_protocol?Visibility::Visible:Visibility::Collapsed);
        ssh.Visibility(p==RemoteProtocol::sftp?Visibility::Visible:Visibility::Collapsed);sudo.Visibility(p==RemoteProtocol::scp?Visibility::Visible:Visibility::Collapsed);
        shell_root.IsEnabled(p==RemoteProtocol::scp||checked(ssh));
        tls_fields.Visibility(web||p==RemoteProtocol::ftps?Visibility::Visible:Visibility::Collapsed);
        partial.Visibility(p==RemoteProtocol::dav?Visibility::Visible:Visibility::Collapsed);implicit_tls.Visibility(p==RemoteProtocol::ftps?Visibility::Visible:Visibility::Collapsed);
        field_header(endpoint,ssh_protocol?tr(L"Host and optional port",L"主机及可选端口"):tr(L"Server endpoint",L"服务器地址"));
        endpoint.PlaceholderText(s3?L"https://s3.us-east-1.amazonaws.com":p==RemoteProtocol::dav?L"https://server.example/dav":ssh_protocol?L"server.example:22":p==RemoteProtocol::ftps?L"ftp://server.example:21":L"ftp://server.example");
        field_header(root,s3?tr(L"Object prefix (optional)",L"对象前缀（可选）"):tr(L"Remote directory",L"远程目录"));
        root.PlaceholderText(s3?L"documents/projects":L"/");
        field_header(user,s3?tr(L"Access key ID",L"访问密钥 ID"):tr(L"Username",L"用户名"));
        field_header(secret,s3?tr(L"Secret access key",L"秘密访问密钥"):ssh_protocol&&!key.Text().empty()?tr(L"Private key passphrase",L"私钥口令"):tr(L"Password",L"密码"));
        auto ro=checked(readonly);mode.IsEnabled(!ro);cache.IsEnabled(!ro&&mode.SelectedIndex()!=2);
        if(ro)policy_note.Text(tr(L"This connection rejects writes. Read and metadata caches remain available.",L"此连接拒绝写入操作，仍可使用读取缓存和元数据缓存。"));
        else if(mode.SelectedIndex()==2)policy_note.Text(s3?tr(L"Direct mode cannot modify parts of an S3 object. Use Automatic or Write back for normal file editing.",L"直接模式无法修改 S3 对象中的部分数据。常规文件编辑请使用自动或写回模式。"):tr(L"Direct mode rejects operations that require a local write cache.",L"直接模式拒绝需要本地写入缓存的操作。"));
        else if(s3)policy_note.Text(tr(L"S3 random writes are staged locally and uploaded on flush. Large objects use native S3 Multipart Upload according to the connection settings.",L"S3 随机写入的数据先保存在本地缓存中，并在刷新时上传。对于较大的对象，程序按照当前连接的设置执行 S3 分块上传。"));
        else policy_note.Text(mode.SelectedIndex()==1?tr(L"Changes are staged locally and uploaded on flush.",L"修改先保存到本地缓存，在刷新时上传。"):tr(L"Use native random writes when available, with local writeback as needed.",L"优先使用服务器的随机写入能力，必要时通过本地缓存完成写回。"));
        auto error=validate();validation.Text(error);validation.Visibility(error.empty()?Visibility::Collapsed:Visibility::Visible);save.IsEnabled(error.empty());test.IsEnabled(error.empty());
        probe.IsEnabled(ssh_protocol&&!endpoint.Text().empty()&&!user.Text().empty());
        if(name.Text().empty())unc.Text(tr(L"The UNC path will appear here.",L"将在此处显示 UNC 路径。"));
        else unc.Text(tr(L"UNC path: ",L"UNC 路径：")+text(u"\\\\"+std::u16string(archive_namespace_host(!ro))+u"\\"+to_utf16(remote_protocol_name(p))+u"\\"+u16(name.Text())));
        // ValueChanged can be raised while a number editor commits its text.
        // Retain the result for an unchanged profile and identify stale results.
        if(*tested_profile){
            bool changed=true;
            try{changed=read()!=**tested_profile;}catch(...){}
            if(changed&&!busy_){tested_profile->reset();test_status.Text(tr(L"Settings changed. Test the connection again.",L"连接设置已修改，请重新测试连接。"));}
        }
    };
    std::weak_ptr<std::function<void()>> weak_update=update;
    auto changed=[weak_update](auto const&,auto const&){if(auto f=weak_update.lock())(*f)();};
    for(auto const& field:{name,endpoint,root,user,bucket,region,fingerprint,key,shell_root,ca})field.TextChanged(changed);
    secret.PasswordChanged(changed);session.PasswordChanged(changed);protocol.SelectionChanged(changed);mode.SelectionChanged(changed);addressing.SelectionChanged(changed);
    protocol.DropDownClosed(changed);mode.DropDownClosed(changed);addressing.DropDownClosed(changed);
    for(auto const& field:{ssh,sudo,partial,implicit_tls,readonly,allow_redirect}){field.Checked(changed);field.Unchecked(changed);}
    for(auto const& field:{cache,read_cache,ttl,timeout,multipart_threshold,multipart_part})field.ValueChanged(changed);
    (*update)();
    const auto baseline=read();
    remote_dirty_=[read,baseline,update]{try{return read()!=baseline;}catch(...){return true;}};
    name.Focus(FocusState::Programmatic);
}
void MainWindow::about_page(){body_.Children().Append(label(tr(L"Settings and about",L"设置与关于"),24));auto appearance=panel();appearance.Children().Append(identify(label(tr(L"Appearance",L"外观"),18),L"AppearanceHeading"));auto current_theme=identify(label(L""),L"CurrentTheme");auto theme_label=[this,current_theme](std::string_view value){current_theme.Text(value=="dark"?tr(L"Current appearance: Dark",L"当前外观：深色"):value=="light"?tr(L"Current appearance: Light",L"当前外观：浅色"):tr(L"Current appearance: System",L"当前外观：跟随系统"));};theme_label(settings_.theme);appearance.Children().Append(current_theme);std::vector<UIElement> themes;auto set_theme=[this,theme_label](std::string value){try{auto s=Settings::load();s.theme=std::move(value);s.save();settings_=s;LayoutRoot().RequestedTheme(s.theme=="dark"?ElementTheme::Dark:s.theme=="light"?ElementTheme::Light:ElementTheme::Default);theme_label(s.theme);}catch(...){report(std::current_exception());}};themes.push_back(button(tr(L"System",L"跟随系统"),[set_theme]{set_theme("system");},L"ThemeSystem"));themes.push_back(button(tr(L"Light",L"浅色"),[set_theme]{set_theme("light");},L"ThemeLight"));themes.push_back(button(tr(L"Dark",L"深色"),[set_theme]{set_theme("dark");},L"ThemeDark"));appearance.Children().Append(command_grid(themes,3,112)); 
    auto explorer=panel();explorer.Children().Append(identify(label(tr(L"File Explorer integration",L"资源管理器集成"),18),L"ExplorerHeading"));
    explorer.Children().Append(identify(label(tr(L"Add the Mount command for supported file types. On Windows 11, signed packages appear in the main context menu; the classic command remains available under Show more options.",L"为支持的文件类型添加挂载命令。Windows 11 中，已签名的扩展包可显示在新版右键菜单中；传统菜单可通过“显示更多选项”访问。")),L"ExplorerIntegrationDescription"));
    auto menu_state=identify(label(L""),L"MountMenuStatus");
    explorer.Children().Append(menu_state);
    auto change_menu=[this](bool enable){
        auto chinese=chinese_;
        run([this,enable,chinese](std::stop_token stop){
            if(stop.stop_requested())throw std::runtime_error("cancelled");
            request_mount_menu(enable,chinese);
            return [this]{navigate(4);};
        },enable?tr(L"Registering Mount command",L"正在注册挂载菜单"):tr(L"Removing Mount command",L"正在删除挂载菜单"));
    };
    auto register_menu=button(tr(L"Register Mount command",L"注册挂载菜单"),[change_menu]{change_menu(true);},L"RegisterMountMenu");
    auto remove_menu=button(tr(L"Remove Mount command",L"删除挂载菜单"),[change_menu]{change_menu(false);},L"RemoveMountMenu");
    const bool installed=mount_menu_installation();
    const auto state=installed?mount_menu_state():MountMenuState::absent;
    menu_state.Text(!installed?tr(L"Available in the installed application",L"请使用已安装的应用程序管理右键菜单"):
        state==MountMenuState::registered?tr(L"Mount command: Registered",L"挂载菜单：已注册"):
        state==MountMenuState::incomplete?tr(L"Mount command: Incomplete registration",L"挂载菜单：注册不完整"):
        tr(L"Mount command: Not registered",L"挂载菜单：未注册"));
    register_menu.IsEnabled(installed&&state!=MountMenuState::registered);
    remove_menu.IsEnabled(installed&&state!=MountMenuState::absent);
    explorer.Children().Append(command_grid({register_menu,remove_menu},2,196));body_.Children().Append(split_page(remote_card(appearance),remote_card(explorer)));
    auto product=panel();product.Children().Append(label(L"WinArchiveFSPro",22));
    product.Children().Append(label(tr(L"Archive browser, filesystem image creator and remote filesystem manager.",L"压缩包浏览器、文件系统镜像创建工具与远程文件系统管理器。")));
    product.Children().Append(label(tr(L"Local archives are read-only. Remote connections can be writable or read-only according to their settings.",L"本地压缩包与镜像采用只读访问；远程连接的读写权限可单独配置。")));
    product.Children().Append(label(L"SquashFS · DwarFS · EROFS · ZIP · 7z · RAR · TAR · ISO · UDF"));
    product.Children().Append(label(L"WebDAV · S3 · FTP · FTPS · SFTP · SCP"));
    product.Children().Append(label(L"C++23 · WinUI 3 · WinFsp",12));
    auto runtime=button(tr(L"Check WinFsp runtime",L"检查 WinFsp 运行时"),[this]{try{status_.Text(text(winfsp_runtime_info()));}catch(...){report(std::current_exception());}},L"CheckRuntime");
    auto tools=button(tr(L"Open tools folder",L"打开工具目录"),[this]{try{open_in_explorer((application_directory()/L"tools").u16string());}catch(...){report(std::current_exception());}},L"OpenToolsDirectory");
    product.Children().Append(command_grid({runtime,tools},2,188));body_.Children().Append(remote_card(product));
}

void MainWindow::apply_command_line(){try{int count=0;auto raw=CommandLineToArgvW(GetCommandLineW(),&count);if(!raw)return;struct Guard{LPWSTR* p;~Guard(){LocalFree(p);}}guard{raw};std::vector<fs::path> args;for(int i=1;i<count;++i)args.emplace_back(raw[i]);if(args.empty())return;if((args[0]==L"--pack-list"||args[0]==L"--server-paste-list")&&args.size()==2){auto list=fs::absolute(args[1]);if(fs::file_size(list)>16u<<20)throw std::runtime_error("selection list too large");std::ifstream in(list,std::ios::binary);if(!in)throw std::runtime_error("cannot read selection list");std::vector<char> bytes((std::istreambuf_iterator<char>(in)),{});if(bytes.size()%2||bytes.size()>16u<<20)throw std::runtime_error("invalid selection list");std::u16string name;for(size_t i=0;i<bytes.size();i+=2){auto ch=static_cast<char16_t>(static_cast<unsigned char>(bytes[i])|(static_cast<unsigned>(static_cast<unsigned char>(bytes[i+1]))<<8));if(ch)name+=ch;else if(!name.empty()){sources_.emplace_back(name);name.clear();}}if(!name.empty())throw std::runtime_error("invalid selection list");in.close();if(fs::equivalent(list.parent_path(),fs::temp_directory_path())&&list.filename().wstring().starts_with(L"wsq")){std::error_code ec;fs::remove(list,ec);}if(args[0]==L"--server-paste-list"){if(sources_.size()<2)throw std::invalid_argument("Invalid server paste selection");auto paths=std::move(sources_);sources_.clear();auto target=paths.front();paths.erase(paths.begin());run([this,target,paths=std::move(paths)](std::stop_token stop){paste_remote_files(target,paths,stop);return [this]{Close();};},tr(L"Copying on remote server",L"正在服务器上复制文件"));}else navigate(1);}else if(args[0]==L"--pack"&&args.size()>1){sources_.assign(args.begin()+1,args.end());navigate(1);}else if(args[0]==L"--batch-extract"&&args.size()>=3){std::vector<fs::path> images(args.begin()+2,args.end());extract_batch_gui(std::make_shared<BatchExtraction>(BatchExtraction{std::move(images),args[1],{},0}));}else if(args[0]==L"--unc"&&args.size()==2){open_image(args[1],3);}else if(args[0]==L"--eject"&&args.size()==2){auto d=args[1].u16string();run([this,d](std::stop_token){eject_volume(d);return [this]{Close();};},tr(L"Ejecting",L"正在弹出"),{},false);}else if(args.size()==1)open_image(args[0]);else if(args.size()==2&&(args[0]==L"--open"||args[0]==L"--mount"||args[0]==L"--extract"))open_image(args[1],args[0]==L"--mount"?1:args[0]==L"--extract"?2:0);else throw std::invalid_argument("invalid command line");}catch(...){report(std::current_exception());}}
}
