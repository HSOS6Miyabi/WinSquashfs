// SPDX-License-Identifier: GPL-3.0-only
#include "pch.h"
#include "MainWindow.xaml.h"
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
Button button(hstring const& title,std::function<void()> action,std::wstring_view id={}){Button b;b.Content(box_value(title));if(!id.empty())AutomationProperties::SetAutomationId(b,hstring(id));b.Click([action=std::move(action)](auto const&,auto const&){action();});return b;}
TextBox box(hstring const& header,hstring const& value=L""){TextBox b;b.Header(box_value(header));b.Text(value);return b;}
CheckBox check(hstring const& title,bool enabled=false){CheckBox c;c.Content(box_value(title));c.IsChecked(enabled);return c;}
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
ComboBox combo(hstring const& header,std::initializer_list<hstring> values,int selected=0){ComboBox c;c.Header(box_value(header));for(auto& v:values)c.Items().Append(box_value(v));c.SelectedIndex(selected);c.HorizontalAlignment(HorizontalAlignment::Stretch);return c;}
NumberBox numeric(hstring const& title,double minimum,double maximum,double value=std::numeric_limits<double>::quiet_NaN()) {NumberBox b;b.Header(box_value(title));b.Minimum(minimum);b.Maximum(maximum);b.SmallChange(1);b.LargeChange(10);b.SpinButtonPlacementMode(NumberBoxSpinButtonPlacementMode::Compact);b.Value(value);return b;}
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
void remote_grid_columns(Grid const& grid,unsigned count){
    if(grid.ColumnDefinitions().Size()==count)return;
    grid.ColumnDefinitions().Clear();grid.RowDefinitions().Clear();
    for(unsigned i=0;i<count;++i){
        ColumnDefinition column;column.Width(GridLength{1,GridUnitType::Star});
        grid.ColumnDefinitions().Append(column);
    }
    const auto size=grid.Children().Size();
    for(unsigned i=0;i<(size+count-1)/count;++i){
        RowDefinition row;row.Height(GridLength{1,GridUnitType::Auto});grid.RowDefinitions().Append(row);
    }
    for(unsigned i=0;i<size;++i){
        auto element=grid.Children().GetAt(i).as<FrameworkElement>();
        Grid::SetColumn(element,static_cast<int>(i%count));
        Grid::SetRow(element,static_cast<int>(i/count));
    }
}
Grid responsive_grid(std::vector<UIElement> const& elements,unsigned maximum,double cell_width){
    Grid grid;grid.ColumnSpacing(10);grid.RowSpacing(8);
    for(auto const& element:elements){
        if(auto field=element.try_as<FrameworkElement>())field.HorizontalAlignment(HorizontalAlignment::Stretch);
        grid.Children().Append(element);
    }
    remote_grid_columns(grid,1);
    grid.SizeChanged([maximum,cell_width](IInspectable const& sender,SizeChangedEventArgs const& args){
        auto width=static_cast<double>(args.NewSize().Width);
        auto count=static_cast<unsigned>(std::clamp(std::floor((width+10)/(cell_width+10)),1.0,static_cast<double>(maximum)));
        remote_grid_columns(sender.as<Grid>(),count);
    });
    return grid;
}
Grid remote_grid(std::initializer_list<UIElement> elements,unsigned maximum=2,double cell_width=260){
    return responsive_grid(std::vector<UIElement>(elements),maximum,cell_width);
}
void management_split_columns(Grid const& grid,bool wide,double left_weight,double right_weight){
    grid.ColumnDefinitions().Clear();grid.RowDefinitions().Clear();
    if(wide){
        ColumnDefinition left;left.Width(GridLength{left_weight,GridUnitType::Star});grid.ColumnDefinitions().Append(left);
        ColumnDefinition right;right.Width(GridLength{right_weight,GridUnitType::Star});grid.ColumnDefinitions().Append(right);
        RowDefinition row;row.Height(GridLength{1,GridUnitType::Auto});grid.RowDefinitions().Append(row);
        for(unsigned i=0;i<grid.Children().Size();++i){
            auto element=grid.Children().GetAt(i).as<FrameworkElement>();
            Grid::SetRow(element,0);Grid::SetColumn(element,static_cast<int>(i));
        }
    }else{
        ColumnDefinition column;column.Width(GridLength{1,GridUnitType::Star});grid.ColumnDefinitions().Append(column);
        for(unsigned i=0;i<grid.Children().Size();++i){
            RowDefinition row;row.Height(GridLength{1,GridUnitType::Auto});grid.RowDefinitions().Append(row);
            auto element=grid.Children().GetAt(i).as<FrameworkElement>();
            Grid::SetColumn(element,0);Grid::SetRow(element,static_cast<int>(i));
        }
    }
}
Grid management_split(UIElement const& left,UIElement const& right,double threshold=1040,double left_weight=0.82,double right_weight=1.18){
    Grid grid;grid.ColumnSpacing(14);grid.RowSpacing(12);
    for(auto const& element:{left,right}){
        if(auto field=element.try_as<FrameworkElement>())field.HorizontalAlignment(HorizontalAlignment::Stretch);
        grid.Children().Append(element);
    }
    management_split_columns(grid,false,left_weight,right_weight);
    grid.SizeChanged([threshold,left_weight,right_weight](IInspectable const& sender,SizeChangedEventArgs const& args){
        management_split_columns(sender.as<Grid>(),args.NewSize().Width>=threshold,left_weight,right_weight);
    });
    return grid;
}
Border remote_card(StackPanel const& content){
    Border card;
    try{
        card=Markup::XamlReader::Load(LR"(<Border xmlns="http://schemas.microsoft.com/winfx/2006/xaml/presentation" Background="{ThemeResource CardBackgroundFillColorDefaultBrush}" BorderBrush="{ThemeResource CardStrokeColorDefaultBrush}" BorderThickness="1" CornerRadius="8"/>)").as<Border>();
    }catch(const hresult_error&){}
    card.Padding(Thickness{16,14,16,14});card.HorizontalAlignment(HorizontalAlignment::Stretch);card.Child(content);
    return card;
}
std::string normalized_remote_root(std::string root,bool prefix){
    if(root.empty())return "/";
    if(prefix&&root.front()!='/')root.insert(root.begin(),'/');
    while(root.size()>1&&root.back()=='/')root.pop_back();
    return root;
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
    try{
        int width=1600,height=1000;RECT work{};
        if(SystemParametersInfoW(SPI_GETWORKAREA,0,&work,0)){
            auto available_width=static_cast<int>(work.right-work.left)-48;
            auto available_height=static_cast<int>(work.bottom-work.top)-48;
            width=std::min(width,std::max(720,available_width));
            height=std::min(height,std::max(600,available_height));
        }
        AppWindow().Resize({width,height});
        AppWindow().SetIcon(text((application_directory()/L"Assets"/L"app-icon.ico").u16string()));
    }catch(const hresult_error&){}
    auto root=LayoutRoot();root.RequestedTheme(settings_.theme=="dark"?ElementTheme::Dark:settings_.theme=="light"?ElementTheme::Light:ElementTheme::Default);root.Padding(Thickness{8,8,8,8});for(int i=0;i<2;++i){RowDefinition row;row.Height(i==0?GridLength{1,GridUnitType::Star}:GridLength{1,GridUnitType::Auto});root.RowDefinitions().Append(row);}
    nav_host_=NavigationView();nav_host_.PaneDisplayMode(NavigationViewPaneDisplayMode::Auto);nav_host_.IsBackButtonVisible(NavigationViewBackButtonVisible::Collapsed);nav_host_.IsSettingsVisible(false);nav_host_.OpenPaneLength(228);nav_host_.CompactModeThresholdWidth(620);nav_host_.ExpandedModeThresholdWidth(990);
    const std::array<hstring,7> titles{tr(L"Browse",L"浏览"),tr(L"Create",L"创建"),tr(L"Mounted archives",L"挂载管理"),tr(L"UNC access",L"UNC 访问"),tr(L"Settings and about",L"设置与关于"),tr(L"Devices",L"设备管理"),tr(L"Remote connections",L"远程连接")};
    const std::array<hstring,7> ids{L"NavBrowse",L"NavPack",L"NavMount",L"NavUnc",L"NavTools",L"NavDevices",L"NavRemote"};
    const std::array<Symbol,7> icons{Symbol::Folder,Symbol::Add,Symbol::Folder,Symbol::Link,Symbol::Setting,Symbol::Phone,Symbol::World};
    for(int i:{0,1,2,3,5,6,4}){NavigationViewItem item;item.Content(box_value(titles[i]));item.Icon(SymbolIcon(icons[i]));item.Tag(box_value(i));identify(item,ids[i]);nav_items_[i]=item;nav_host_.MenuItems().Append(item);}
    nav_host_.SelectionChanged([this](auto const&,NavigationViewSelectionChangedEventArgs const& args){if(auto item=args.SelectedItem().try_as<NavigationViewItem>()){auto page=unbox_value<int>(item.Tag());if(page!=page_)navigate(page);}});
    Grid content;RowDefinition area;area.Height(GridLength{1,GridUnitType::Star});content.RowDefinitions().Append(area);RowDefinition actions;actions.Height(GridLength{1,GridUnitType::Auto});content.RowDefinitions().Append(actions);
    scroll_=ScrollViewer();scroll_.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);scroll_.HorizontalScrollBarVisibility(ScrollBarVisibility::Disabled);scroll_.HorizontalScrollMode(ScrollMode::Disabled);scroll_.HorizontalContentAlignment(HorizontalAlignment::Stretch);identify(scroll_,L"PageScroll");body_=panel();body_.HorizontalAlignment(HorizontalAlignment::Stretch);body_.MaxWidth(1540);body_.Spacing(10);body_.DragOver([this](auto const&,DragEventArgs const& args){if(!busy_&&(page_==0||page_==1)&&args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))args.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);});body_.Drop([this](auto const&,DragEventArgs const& args){if(page_==0||page_==1)accept_drop(args,page_==1);});body_.Margin(Thickness{16,12,16,12});scroll_.Content(body_);content.Children().Append(scroll_);
    page_actions_=panel(true);page_actions_.MaxWidth(1540);page_actions_.Margin(Thickness{16,8,16,8});
    page_actions_host_=ContentControl();page_actions_host_.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    page_actions_host_.Content(page_actions_);Grid::SetRow(page_actions_host_,1);content.Children().Append(page_actions_host_);
    nav_host_.Content(content);Grid::SetRow(nav_host_,0);root.Children().Append(nav_host_);
    Grid footer;footer.ColumnSpacing(8);
    for(auto unit:{GridUnitType::Auto,GridUnitType::Auto,GridUnitType::Star}){
        ColumnDefinition column;column.Width(GridLength{1,unit});footer.ColumnDefinitions().Append(column);
    }
    progress_=ProgressRing();progress_.Width(20);progress_.Height(20);progress_.IsActive(false);
    progress_.Visibility(Visibility::Collapsed);progress_.VerticalAlignment(VerticalAlignment::Center);footer.Children().Append(progress_);
    cancel_=button(tr(L"Cancel operation",L"取消操作"),[this]{stop_.request_stop();},L"OperationCancel");
    cancel_.IsEnabled(false);cancel_.Visibility(Visibility::Collapsed);Grid::SetColumn(cancel_,1);footer.Children().Append(cancel_);
    status_=identify(label(tr(L"Ready",L"就绪")),L"StatusText");status_.VerticalAlignment(VerticalAlignment::Center);
    status_.MaxLines(3);status_.TextTrimming(TextTrimming::CharacterEllipsis);
    Grid::SetColumn(status_,2);footer.Children().Append(status_);Grid::SetRow(footer,1);root.Children().Append(footer);
    mount_timer_=DispatcherQueue().CreateTimer();mount_timer_.Interval(std::chrono::seconds(1));mount_timer_.Tick([this](auto const&,auto const&){auto count=mounts_.size();std::erase_if(mounts_,[](auto& m){return !m->mounted();});if(count!=mounts_.size()&&!busy_){refresh_mounts();refresh_drive_choices();}if(!busy_)check_source();});mount_timer_.Start();
    AppWindow().Closing([this](auto const&,Microsoft::UI::Windowing::AppWindowClosingEventArgs const& args){
        if(remote_confirmation_open_){args.Cancel(true);return;}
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
    remote_dirty_={};page_=page;++preview_revision_;preview_stop_.request_stop();device_stop_.request_stop();
    if(nav_host_.SelectedItem()!=nav_items_[page])nav_host_.SelectedItem(nav_items_[page]);
    pack_sources_changed_={};body_.Children().Clear();page_actions_.Children().Clear();page_actions_.Orientation(Orientation::Horizontal);
    body_.AllowDrop(false);scroll_.ChangeView(nullptr,0.0,nullptr,true);
    try{switch(page){case 0:browser();break;case 1:creator();break;case 2:mount_page();break;case 3:unc_page();break;case 4:about_page();break;case 5:device_page();break;default:remote_page();}}
    catch(...){report(std::current_exception());}
}
void MainWindow::browser(){
    auto children=body_.Children();children.Append(label(tr(L"Archive browser",L"存档浏览器"),24));
    image_summary_=identify(label(L""),L"ImageSummary");children.Append(image_summary_);
    std::vector<UIElement> commands;
    commands.push_back(button(tr(L"Open archive",L"打开存档"),[this]{try{auto p=pick(false,false,false,true);if(!p.empty())open_image(p.front());}catch(...){report(std::current_exception());}},L"OpenImage"));
    auto recent=button(tr(L"Recent",L"最近打开"),[]{});MenuFlyout menu;for(auto& p:recent_images()){MenuFlyoutItem item;item.Text(text(p.u16string()));item.Click([this,p](auto const&,auto const&){open_image(p);});menu.Items().Append(item);}MenuFlyoutItem clear;clear.Text(tr(L"Clear history",L"清除历史记录"));clear.Click([this](auto const&,auto const&){try{clear_recent_images();navigate(0);}catch(...){report(std::current_exception());}});menu.Items().Append(clear);recent.Flyout(menu);commands.push_back(recent);
    close_button_=button(tr(L"Close",L"关闭"),[this]{archive_.reset();directory_.reset();image_.clear();refresh_entries();},L"CloseImage");
    commands.push_back(close_button_);
    auto passwords=button(tr(L"Passwords",L"存档密码"),[]{});
    MenuFlyout password_menu;
    MenuFlyoutItem unlock;unlock.Text(tr(L"Unlock archive",L"解锁存档"));identify(unlock,L"UnlockArchive");
    unlock.Click([this](auto const&,auto const&){unlock_archive();});password_menu.Items().Append(unlock);
    MenuFlyoutItem forget;forget.Text(tr(L"Forget saved password",L"删除已保存的密码"));identify(forget,L"ForgetArchivePassword");
    forget.Click([this](auto const&,auto const&){try{auto p=pick(false,false,false,true);if(!p.empty()){forget_archive_password(p.front());status_.Text(tr(L"Password removed",L"已删除密码"));}}catch(...){report(std::current_exception());}});
    password_menu.Items().Append(forget);passwords.Flyout(password_menu);commands.push_back(passwords);
    up_button_=button(tr(L"Up",L"上一级"),[this]{if(directory_)if(auto p=directory_->parent.lock()){directory_=p;refresh_entries();}},L"UpDirectory");
    commands.push_back(button(tr(L"Batch extract",L"批量提取"),[this]{try{
        auto images=pick(false,true,false,true);if(images.empty())return;auto destination=pick(true);if(destination.empty())return;auto output=destination.front();
        extract_batch_gui(std::make_shared<BatchExtraction>(BatchExtraction{std::move(images),std::move(output),{},0}));
    }catch(...){report(std::current_exception());}},L"BatchExtract"));children.Append(responsive_grid(commands,5,112));
    drive_choice_=identify(combo(tr(L"Drive letter",L"盘符"),{tr(L"Automatic",L"自动")}),L"DriveChoice");drive_choice_.MinWidth(100);refresh_drive_choices();
    mount_button_=button(tr(L"Mount archive",L"挂载存档"),[this]{mount_image();},L"MountImage");accent(mount_button_);mount_button_.VerticalAlignment(VerticalAlignment::Bottom);
    verify_button_=button(tr(L"Verify",L"校验"),[this]{if(!archive_)return;auto tree=archive_;run([this,tree](std::stop_token s){auto r=tree->verify(s);return [this,r]{status_.Text(text(std::to_string(r.files)+" files / "+std::to_string(r.bytes)+" bytes"));};},tr(L"Verifying",L"正在校验"));},L"VerifyImage");
    verify_button_.VerticalAlignment(VerticalAlignment::Bottom);children.Append(remote_grid({drive_choice_,mount_button_,verify_button_},3,120));
    extract_selected_button_=button(tr(L"Extract selected",L"提取选中项"),[this]{extract(false);},L"ExtractSelected");
    extract_all_button_=button(tr(L"Extract all",L"全部提取"),[this]{extract(true);},L"ExtractAll");
    open_unc_button_=button(tr(L"Open UNC",L"打开 UNC"),[this]{if(!image_.empty())open_image(image_,4);},L"OpenUnc");
    copy_unc_button_=button(tr(L"Copy UNC path",L"复制 UNC 路径"),[this]{try{if(image_.empty())return;Windows::ApplicationModel::DataTransfer::DataPackage data;data.SetText(text(Settings::load().unc_path(image_)));Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(data);}catch(...){report(std::current_exception());}},L"CopyUnc");
    page_actions_.Orientation(Orientation::Vertical);
    page_actions_.Children().Append(remote_grid({extract_selected_button_,extract_all_button_,open_unc_button_,copy_unc_button_},4,126));
    address_=identify(box(tr(L"Archive path",L"存档内路径")),L"ArchivePath");address_.KeyDown([this](auto const&,Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e){if(e.Key()==Windows::System::VirtualKey::Enter&&archive_){try{auto node=archive_->find(u16(address_.Text()));if(node)node=archive_->resolve_link(node);if(!node||node->info.kind!=FileKind::directory)throw std::runtime_error("directory not found");directory_=node;refresh_entries();}catch(...){report(std::current_exception());}}});Grid path_row;path_row.ColumnSpacing(8);ColumnDefinition up_col;up_col.Width(GridLength{1,GridUnitType::Auto});path_row.ColumnDefinitions().Append(up_col);ColumnDefinition address_col;address_col.Width(GridLength{1,GridUnitType::Star});path_row.ColumnDefinitions().Append(address_col);up_button_.VerticalAlignment(VerticalAlignment::Bottom);path_row.Children().Append(up_button_);Grid::SetColumn(address_,1);path_row.Children().Append(address_);children.Append(path_row);
    filter_=identify(box(tr(L"Filter by name",L"按名称筛选")),L"FileFilter");filter_.TextChanged([this](auto const&,auto const&){if(!busy_){status_.Text(tr(L"Ready",L"就绪"));refresh_entries();}});
    Grid search_row;search_row.ColumnSpacing(8);ColumnDefinition search_text;search_text.Width(GridLength{1,GridUnitType::Star});search_row.ColumnDefinitions().Append(search_text);ColumnDefinition search_action;search_action.Width(GridLength{1,GridUnitType::Auto});search_row.ColumnDefinitions().Append(search_action);
    search_row.Children().Append(filter_);search_button_=button(tr(L"Search subfolders",L"搜索子目录"),[this]{search_subtree();},L"SearchSubtree");search_button_.VerticalAlignment(VerticalAlignment::Bottom);Grid::SetColumn(search_button_,1);search_row.Children().Append(search_button_);children.Append(search_row);
    entries_=identify(ListView(),L"FileList");entries_.Height(204);entries_.SelectionMode(ListViewSelectionMode::Single);entries_.SelectionChanged([this](auto const&,auto const&){if(!busy_){update_browser_buttons();preview_selected();}});entries_.DoubleTapped([this](auto const&,auto const&){try{auto i=entries_.SelectedIndex();if(i>=0&&static_cast<size_t>(i)<visible_.size()&&archive_){auto node=archive_->resolve_link(visible_[i]);if(node&&node->info.kind==FileKind::directory){directory_=node;refresh_entries();}}}catch(...){report(std::current_exception());}});
    preview_=identify(box(tr(L"Preview / metadata",L"预览及属性")),L"FilePreview");preview_.AcceptsReturn(true);preview_.IsReadOnly(true);preview_.TextWrapping(TextWrapping::Wrap);preview_.Height(204);children.Append(remote_grid({entries_,preview_},2,260));
    body_.AllowDrop(true);refresh_entries();
}
void MainWindow::update_browser_buttons(){
    const bool opened=static_cast<bool>(archive_);
    for(auto const& control:{mount_button_,close_button_,verify_button_,extract_all_button_,open_unc_button_,copy_unc_button_})
        if(control)control.IsEnabled(opened);
    if(up_button_)up_button_.IsEnabled(opened&&directory_&&!directory_->parent.expired());
    if(search_button_)search_button_.IsEnabled(opened&&directory_&&filter_&&!filter_.Text().empty());
    if(extract_selected_button_){
        const auto index=entries_?entries_.SelectedIndex():-1;
        extract_selected_button_.IsEnabled(opened&&index>=0&&static_cast<std::size_t>(index)<visible_.size());
    }
}
void MainWindow::refresh_entries(){if(!entries_||page_!=0)return;++preview_revision_;preview_stop_.request_stop();entries_.Items().Clear();visible_.clear();if(preview_)preview_.Text(L"");update_browser_buttons();if(!archive_||!directory_){address_.Text(L"");image_summary_.Text(tr(L"Open an archive or filesystem image to browse, extract or mount its files.",L"打开压缩包或文件系统镜像，浏览、提取或挂载其中的文件。"));ToolTipService::SetToolTip(image_summary_,box_value(L""));return;}try{auto info=archive_->info();auto image_title=image_.filename().u16string();if(image_title.empty())image_title=image_.u16string();image_summary_.Text(text(image_title+u" · "+to_utf16(format_name(info.format))+u" · "+to_utf16(std::to_string(info.image_size))+u" B"));ToolTipService::SetToolTip(image_summary_,box_value(text(image_.u16string())));std::u16string path;for(auto p=directory_;p&&p->parent.lock();p=p->parent.lock())path=u"\\"+p->windows_name+path;address_.Text(text(path.empty()?u"\\":path));auto filter=lower(std::wstring(filter_.Text()));for(auto& n:archive_->children(directory_)){auto name=text(display_name(n));if(!filter.empty()&&lower(std::wstring(name)).find(filter)==std::wstring::npos&&lower(std::wstring(text(n->windows_name))).find(filter)==std::wstring::npos)continue;visible_.push_back(n);auto suffix=n->info.kind==FileKind::directory?tr(L"  [Folder]",L"  [文件夹]"):n->info.kind==FileKind::symlink?tr(L"  [Link]",L"  [符号链接]"):n->info.kind==FileKind::special?tr(L"  [Special]",L"  [特殊文件]"):text("  "+std::to_string(n->info.size)+" B");entries_.Items().Append(box_value(hstring(std::wstring(name)+std::wstring(suffix))));}}catch(...){report(std::current_exception());}}
void MainWindow::search_subtree(){
    if(!archive_||!directory_||filter_.Text().empty())return;
    auto tree=archive_;auto directory=directory_;auto query=u16(filter_.Text());
    run([this,tree,directory,query](std::stop_token token){
        auto result=tree->search(directory,query,10000,token);
        return [this,tree,result=std::move(result)]{
            ++preview_revision_;preview_stop_.request_stop();entries_.Items().Clear();visible_.clear();preview_.Text(L"");
            for(auto& node:result.nodes){visible_.push_back(node);auto name=text(tree->path_of(node));auto suffix=node->info.kind==FileKind::directory?tr(L"  [Folder]",L"  [文件夹]"):node->info.kind==FileKind::symlink?tr(L"  [Link]",L"  [符号链接]"):node->info.kind==FileKind::special?tr(L"  [Special]",L"  [特殊文件]"):text("  "+std::to_string(node->info.size)+" B");entries_.Items().Append(box_value(hstring(std::wstring(name)+std::wstring(suffix))));}
            update_browser_buttons();
            auto count=text(std::to_string(result.nodes.size()));
            auto message=result.truncated?tr(L"+ results; refine the search",L" 个以上结果，请缩小搜索范围"):tr(result.nodes.size()==1?L" result":L" results",L" 个搜索结果");
            status_.Text(hstring(std::wstring(count)+std::wstring(message)));
        };
    },tr(L"Searching subfolders",L"正在搜索子目录"));
}
fire_and_forget MainWindow::preview_selected(){
    auto lifetime=get_strong();preview_stop_.request_stop();preview_stop_=std::stop_source();auto token=preview_stop_.get_token();auto revision=++preview_revision_;auto i=entries_.SelectedIndex();if(!preview_)co_return;if(!archive_||i<0||static_cast<size_t>(i)>=visible_.size()){preview_.Text(L"");co_return;}auto node=visible_[i];auto tree=archive_;auto heading=display_name(node)+to_utf16("\n"+std::to_string(node->info.size)+" B\n");preview_.Text(text(heading));if(node->info.kind==FileKind::special){preview_.Text(hstring(std::wstring(text(heading))+std::wstring(tr(L"\nSpecial filesystem object; no byte stream is exposed.",L"\n特殊文件系统对象，不提供数据流。"))));co_return;}if(node->info.kind!=FileKind::regular&&node->info.kind!=FileKind::symlink)co_return;
    apartment_context ui;std::u16string value;std::exception_ptr error;co_await resume_background();try{if(node->info.kind==FileKind::symlink){auto target=tree->read_link(node);value=u"→ "+to_utf16(target);}else{std::vector<std::byte> bytes(static_cast<size_t>(std::min<uint64_t>(node->info.size,4096)));auto n=tree->read(node,0,bytes,token);std::string content;if(n)content.assign(reinterpret_cast<const char*>(bytes.data()),n);try{if(content.find('\0')!=std::string::npos)throw std::runtime_error("binary");value=to_utf16(content);}catch(...){std::ostringstream out;out<<std::hex<<std::setfill('0');for(size_t k=0;k<n;++k){out<<std::setw(2)<<std::to_integer<unsigned>(bytes[k])<<((k%16==15)?'\n':' ');}value=to_utf16(out.str());}}}catch(...){error=std::current_exception();}try{co_await ui;}catch(...){co_return;}if(closing_||page_!=0||revision!=preview_revision_||token.stop_requested())co_return;if(error){report(error);co_return;}preview_.Text(text(heading+u"\n"+value));
}
fire_and_forget MainWindow::accept_drop(DragEventArgs args,bool create){auto lifetime=get_strong();auto deferral=args.GetDeferral();try{if(!busy_&&!closing_&&args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())){auto items=co_await args.DataView().GetStorageItemsAsync();if(!closing_&&!busy_){std::vector<fs::path> paths;for(auto item:items)if(!item.Path().empty())paths.emplace_back(u16(item.Path()));if(create){for(auto& p:paths)if(std::find(sources_.begin(),sources_.end(),p)==sources_.end())sources_.push_back(p);refresh_sources();}else if(!paths.empty())open_image(paths.front());}}}catch(...){if(!closing_)report(std::current_exception());}deferral.Complete();}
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
        PasswordBox input;input.Header(box_value(tr(L"Archive password",L"存档密码")));input.MaxLength(1024);identify(input,L"ArchivePassword");
        content.Children().Append(input);
        auto remember=identify(check(tr(L"Remember password after signing out",L"注销后仍记住密码")),L"ArchiveRememberPassword");
        content.Children().Append(remember);
        content.Children().Append(label(tr(L"Otherwise, the password is kept for the current Windows sign-in session.",L"默认仅在当前 Windows 登录会话中保存密码。"),12));
        auto message=identify(label(rejected?tr(L"Incorrect password or damaged encrypted data. Try again.",L"密码错误或加密数据已损坏，请重新输入。"):hstring{}),L"ArchivePasswordError");
        content.Children().Append(message);
        ProgressRing progress;progress.Width(24);progress.Height(24);progress.IsActive(false);progress.Visibility(Visibility::Collapsed);
        identify(progress,L"ArchivePasswordProgress");content.Children().Append(progress);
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
    for(auto& p:sources_)source_list_.Items().Append(box_value(text(p.u16string())));
    source_list_.Header(box_value(sources_.empty()?tr(L"No sources yet. Add or drop files and folders here.",L"尚未添加文件。可添加文件、文件夹或直接拖放。"):text(std::to_string(sources_.size()))+tr(L" sources selected",L" 个源文件或文件夹")));
    source_list_.Height(sources_.empty()?60.0:std::clamp(44.0+32.0*sources_.size(),92.0,204.0));
    if(pack_sources_changed_)pack_sources_changed_();
}
void MainWindow::creator(){auto children=body_.Children();children.Append(label(tr(L"Create archive",L"创建存档"),24));auto source_card=panel();source_card.Children().Append(label(tr(L"Source files and folders",L"源文件与文件夹"),18));std::vector<UIElement> tools;auto append=[this](bool folder){try{auto selected=pick(folder,true);for(auto& p:selected)if(std::find(sources_.begin(),sources_.end(),p)==sources_.end())sources_.push_back(p);refresh_sources();}catch(...){report(std::current_exception());}};tools.push_back(button(tr(L"Add files",L"添加文件"),[append]{append(false);}));tools.push_back(button(tr(L"Add folders",L"添加文件夹"),[append]{append(true);}));tools.push_back(button(tr(L"Remove",L"移除"),[this]{std::vector<fs::path> selected;for(auto item:source_list_.SelectedItems())selected.emplace_back(u16(unbox_value<hstring>(item)));std::erase_if(sources_,[&](auto& p){return std::find(selected.begin(),selected.end(),p)!=selected.end();});refresh_sources();}));tools.push_back(button(tr(L"Clear",L"清空"),[this]{sources_.clear();refresh_sources();}));source_card.Children().Append(responsive_grid(tools,4,112));source_list_=identify(ListView(),L"SourceList");source_list_.SelectionMode(ListViewSelectionMode::Multiple);body_.AllowDrop(true);source_card.Children().Append(source_list_);children.Append(remote_card(source_card));refresh_sources();
    auto format=combo(tr(L"Format",L"格式"),{L"SquashFS",L"DwarFS",L"EROFS"});auto preset=combo(tr(L"Compression preset",L"压缩预设"),{tr(L"1 — Store",L"1 — 存储"),tr(L"2 — Fastest",L"2 — 最快"),tr(L"3 — Fast",L"3 — 快速"),tr(L"4 — Balanced",L"4 — 均衡"),tr(L"5 — High",L"5 — 高压缩"),tr(L"6 — Very high",L"6 — 很高"),tr(L"7 — Maximum",L"7 — 最大"),tr(L"8 — Extreme",L"8 — 极限")},3);identify(format,L"ImageFormat");identify(preset,L"CompressionPreset");auto destination_card=panel();destination_card.Children().Append(label(tr(L"Output and compression",L"输出与压缩"),18));destination_card.Children().Append(remote_grid({format,preset},2,250));auto separate=identify(check(tr(L"Create a separate archive for each source",L"将每个源文件或目录分别创建为一个存档")),L"SeparateArchives");destination_card.Children().Append(separate);auto output=identify(box(tr(L"Output image",L"输出镜像")),L"PackOutput");if(!sources_.empty()){auto first=sources_.front();output.Text(text((first.parent_path()/(sources_.size()==1?first.stem():fs::path(L"archive"))).u16string()));}Grid output_row;output_row.ColumnSpacing(8);ColumnDefinition path_column;path_column.Width(GridLength{1,GridUnitType::Star});output_row.ColumnDefinitions().Append(path_column);ColumnDefinition pick_column;pick_column.Width(GridLength{1,GridUnitType::Auto});output_row.ColumnDefinitions().Append(pick_column);output_row.Children().Append(output);auto choose_output=button(tr(L"Choose output",L"选择输出路径"),[this,output,separate]{try{auto p=checked(separate)?pick(true):pick(false,false,true);if(!p.empty())output.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"ChooseOutput");choose_output.VerticalAlignment(VerticalAlignment::Bottom);Grid::SetColumn(choose_output,1);output_row.Children().Append(choose_output);destination_card.Children().Append(output_row);children.Append(remote_card(destination_card));
    auto update_output=[this,output,separate]{bool batch=checked(separate);output.Header(box_value(batch?tr(L"Output directory",L"输出目录"):tr(L"Output image",L"输出镜像")));if(!sources_.empty()){auto first=sources_.front();output.Text(text((batch?first.parent_path():first.parent_path()/(sources_.size()==1?first.stem():fs::path(L"archive"))).u16string()));}else output.Text(L"");};
    separate.Checked([update_output](auto const&,auto const&){update_output();});separate.Unchecked([update_output](auto const&,auto const&){update_output();});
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
    advanced.Children().Append(gzip_window);advanced.Children().Append(lzo);
    choose_excludes.VerticalAlignment(VerticalAlignment::Bottom);auto exclusion=remote_grid({excludes,choose_excludes},2,220);advanced.Children().Append(exclusion);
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
    auto reset=button(tr(L"Reset options",L"恢复默认设置"),[preset,custom,update]{custom.IsChecked(false);preset.SelectedIndex(3);update();},L"ResetPack");
    page_actions_.Orientation(Orientation::Vertical);page_actions_.Children().Append(remote_grid({create_button,reset},2,168));
    auto weak_output=make_weak(output);auto weak_create=make_weak(create_button);auto weak_separate=make_weak(separate);
    auto validate_create=[this,weak_output,weak_create]{
        auto output=weak_output.get();auto create=weak_create.get();
        if(output&&create)create.IsEnabled(!sources_.empty()&&!output.Text().empty());
    };
    output.TextChanged([validate_create](auto const&,auto const&){validate_create();});
    pack_sources_changed_=[this,weak_output,weak_separate,validate_create]{
        auto output=weak_output.get();auto separate=weak_separate.get();
        if(output&&separate&&output.Text().empty()&&!sources_.empty()){
            auto first=sources_.front();output.Text(text((checked(separate)?first.parent_path():first.parent_path()/(sources_.size()==1?first.stem():fs::path(L"archive"))).u16string()));
        }
        validate_create();
    };
    validate_create();
}
void MainWindow::refresh_mounts(){
    if(!mount_list_||page_!=2)return;
    mount_list_.Items().Clear();
    for(auto& m:mounts_){
        ListViewItem item;item.MinHeight(60);item.Padding({12,8,12,8});auto line=panel();line.Spacing(2);
        auto drive=identify(label(text(m->drive()),16),L"MountedDrive");
        auto source=identify(label(text(m->source().u16string()),12),L"MountedSource");source.TextWrapping(TextWrapping::NoWrap);source.TextTrimming(TextTrimming::CharacterEllipsis);
        ToolTipService::SetToolTip(source,box_value(text(m->source().u16string())));
        line.Children().Append(drive);line.Children().Append(source);item.Content(line);
        item.HorizontalContentAlignment(HorizontalAlignment::Stretch);
        AutomationProperties::SetName(item,text(m->drive()+u"  "+m->source().u16string()));
        mount_list_.Items().Append(item);
    }
    mount_empty_.Visibility(mounts_.empty()?Visibility::Visible:Visibility::Collapsed);
    mount_list_.Visibility(mounts_.empty()?Visibility::Collapsed:Visibility::Visible);
    mount_list_.Height(std::clamp(12.0+64.0*static_cast<double>(mounts_.size()),72.0,320.0));
    mount_open_button_.IsEnabled(false);mount_eject_button_.IsEnabled(false);
}
void MainWindow::mount_page(){
    auto children=body_.Children();
    children.Append(label(tr(L"Mounted archives",L"挂载管理"),24));
    children.Append(label(tr(L"Manage mounted archives on the left and mount or operate on the selected volume on the right.",L"左侧查看已挂载存档，右侧选择盘符、挂载新存档或操作当前选中的卷。")));

    auto mounted=panel();mounted.Children().Append(label(tr(L"Mounted volumes",L"已挂载的卷"),18));
    mount_empty_=identify(label(tr(L"No archives are mounted. Select Mount archive to choose a local archive.",L"当前没有已挂载的存档。请选择“挂载存档”选择本地存档。")),L"MountEmpty");
    mounted.Children().Append(mount_empty_);
    mount_list_=identify(ListView(),L"MountedList");mount_list_.MinHeight(72);mount_list_.MaxHeight(320);mount_list_.HorizontalContentAlignment(HorizontalAlignment::Stretch);
    mounted.Children().Append(mount_list_);

    auto controls=panel();controls.Children().Append(label(tr(L"Mount and volume actions",L"挂载与卷操作"),18));
    drive_choice_=identify(combo(tr(L"Drive letter",L"盘符"),{tr(L"Automatic",L"自动")}),L"DriveChoice");refresh_drive_choices();
    auto mount=button(tr(L"Mount archive",L"挂载存档"),[this]{try{auto p=pick(false,false,false,true);if(!p.empty())mount_path(p.front(),drive_choice_.SelectedIndex()>0?u16(unbox_value<hstring>(drive_choice_.SelectedItem())):std::u16string{});}catch(...){report(std::current_exception());}},L"MountOtherImage");accent(mount);mount.VerticalAlignment(VerticalAlignment::Bottom);
    mount_open_button_=button(tr(L"Open",L"打开"),[this]{auto i=mount_list_.SelectedIndex();if(i>=0&&static_cast<size_t>(i)<mounts_.size())try{open_in_explorer(mounts_[i]->drive()+u"\\");}catch(...){report(std::current_exception());}},L"OpenMountedImage");mount_open_button_.VerticalAlignment(VerticalAlignment::Bottom);
    mount_eject_button_=button(tr(L"Eject",L"弹出"),[this]{auto i=mount_list_.SelectedIndex();if(i<0||static_cast<size_t>(i)>=mounts_.size())return;auto m=mounts_[i];run([this,m](std::stop_token){m->unmount();return [this,m]{std::erase(mounts_,m);refresh_mounts();};},tr(L"Ejecting",L"正在弹出"));},L"UnmountImage");mount_eject_button_.VerticalAlignment(VerticalAlignment::Bottom);
    controls.Children().Append(drive_choice_);
    controls.Children().Append(mount);
    controls.Children().Append(remote_grid({mount_open_button_,mount_eject_button_},2,150));

    mount_list_.SelectionChanged([this](auto const&,auto const&){auto i=mount_list_.SelectedIndex();bool valid=i>=0&&static_cast<size_t>(i)<mounts_.size();mount_open_button_.IsEnabled(valid);mount_eject_button_.IsEnabled(valid);});
    auto split=identify(management_split(remote_card(mounted),remote_card(controls),1000,0.9,1.1),L"MountManagementSplit");
    children.Append(split);
    refresh_mounts();
}
void MainWindow::unc_page(){
    auto children=body_.Children();
    children.Append(label(tr(L"UNC access",L"UNC 访问"),24));
    children.Append(label(tr(L"Review UNC status and exposed paths on the left. Configure namespace, cache and startup settings on the right.",L"左侧查看 UNC 运行状态和公开路径，右侧配置命名空间、缓存及启动设置。")));
    try{settings_=Settings::load();}catch(...){report(std::current_exception());}

    auto left=panel();left.Children().Append(label(tr(L"Service and published paths",L"服务与公开路径"),18));
    auto state=identify(label(agent_running()?tr(L"Running",L"运行中"):tr(L"Stopped",L"已停止")),L"UncStatus");
    left.Children().Append(state);
    if(!image_.empty()){
        try{
            auto unc=Settings::load().unc_path(image_);
            auto target=identify(box(tr(L"Current archive path",L"当前存档路径"),text(unc)),L"UncImagePath");target.IsReadOnly(true);left.Children().Append(target);
            auto links=panel(true);
            links.Children().Append(button(tr(L"Copy UNC path",L"复制 UNC 路径"),[this,unc]{try{Windows::ApplicationModel::DataTransfer::DataPackage d;d.SetText(text(unc));Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(d);}catch(...){report(std::current_exception());}},L"CopyUnc"));
            links.Children().Append(button(tr(L"Open UNC",L"打开 UNC"),[this]{if(!image_.empty())open_image(image_,4);},L"OpenUnc"));
            left.Children().Append(links);
        }catch(...){}
    }

    auto alias_editor=panel();
    auto extra=std::make_shared<std::vector<LocalAlias>>(settings_.extra_shares);
    auto list=identify(ListView(),L"ExtraShareList");list.Height(150);alias_editor.Children().Append(list);
    auto refresh=[list,extra]{list.Items().Clear();for(auto const& item:*extra)list.Items().Append(box_value(text(item.name+u"  ·  "+item.root.u16string())));};refresh();
    auto name=identify(box(tr(L"Alias",L"别名")),L"ExtraShareName");auto path=identify(box(tr(L"Directory",L"目录")),L"ExtraSharePath");
    alias_editor.Children().Append(name);alias_editor.Children().Append(path);
    auto extra_actions=panel(true);
    extra_actions.Children().Append(button(tr(L"Browse",L"浏览"),[this,path]{try{auto p=pick(true);if(!p.empty())path.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}}));
    auto root=box(tr(L"Source directory",L"源目录"),text(settings_.root.u16string()));
    auto alias=box(tr(L"Share name",L"共享名称"),text(settings_.alias));
    extra_actions.Children().Append(button(tr(L"Add alias",L"添加别名"),[this,extra,name,path,refresh,alias,root]{try{
        auto n=u16(name.Text());auto p=fs::path(u16(path.Text()));auto duplicate=[&](std::u16string_view other){WindowsNameLess less;return !less(other,n)&&!less(n,other);};
        if(n.empty()||n.size()>64||n.find_first_of(u"\\/:*\"?<>| ")!=std::u16string::npos||n==u"."||n==u".."||n.back()==u'.'||duplicate(u"UNC")||duplicate(u"mtp")||duplicate(u"adb")||duplicate(u"adb.r")||duplicate(u16(alias.Text()))||p.empty()||!p.is_absolute()||extra->size()>=64||std::any_of(extra->begin(),extra->end(),[&](auto const& item){return duplicate(item.name);}))throw std::invalid_argument("invalid or duplicate directory alias");
        extra->push_back({std::move(n),std::move(p)});name.Text(L"");path.Text(L"");refresh();status_.Text(tr(L"Directory alias added. Save and apply to activate it.",L"已添加目录别名，请保存并应用。"));
    }catch(...){report(std::current_exception());}},L"AddExtraShare"));
    extra_actions.Children().Append(button(tr(L"Remove alias",L"删除别名"),[extra,list,refresh]{auto i=list.SelectedIndex();if(i>=0&&static_cast<std::size_t>(i)<extra->size()){extra->erase(extra->begin()+i);refresh();}},L"RemoveExtraShare"));
    alias_editor.Children().Append(extra_actions);
    auto alias_expander=identify(Expander(),L"ExtraShareEditor");alias_expander.Header(box_value(tr(L"Additional directory aliases",L"其他目录别名")));alias_expander.Content(alias_editor);left.Children().Append(alias_expander);
    left.Children().Append(label(L"\\\\afr$\\path\\image.squashfs\n\\\\afr$\\UNC\\server\\share\\image.dwarfs\n\\\\afr$\\C\\image.erofs"));

    auto right=panel();right.Children().Append(label(tr(L"UNC settings",L"UNC 设置"),18));
    Grid root_row;root_row.ColumnSpacing(8);ColumnDefinition root_column;root_column.Width(GridLength{1,GridUnitType::Star});root_row.ColumnDefinitions().Append(root_column);ColumnDefinition browse_column;browse_column.Width(GridLength{1,GridUnitType::Auto});root_row.ColumnDefinitions().Append(browse_column);root_row.Children().Append(root);
    auto browse_root=button(tr(L"Browse",L"浏览"),[this,root]{try{auto p=pick(true);if(!p.empty())root.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"BrowseUncRoot");browse_root.VerticalAlignment(VerticalAlignment::Bottom);Grid::SetColumn(browse_root,1);root_row.Children().Append(browse_root);
    right.Children().Append(root_row);right.Children().Append(alias);
    auto idle=numeric(tr(L"Idle timeout (seconds)",L"空闲超时（秒）"),0,86400,settings_.idle_seconds);
    auto max=numeric(tr(L"Maximum idle archives",L"最大空闲存档数"),0,1024,settings_.max_idle_images);
    auto memory=numeric(tr(L"Cache per archive (MiB)",L"每个存档的缓存（MiB）"),0,4096,settings_.cache_mib);
    auto total_memory=numeric(tr(L"Total decoded-data cache (MiB)",L"解压数据缓存总容量（MiB）"),0,4096,settings_.total_cache_mib);
    right.Children().Append(remote_grid({idle,max,memory},3,180));right.Children().Append(total_memory);
    auto drives=check(tr(L"Expose local and mapped drives",L"公开本地和映射的驱动器"),settings_.include_drives);
    auto login=check(tr(L"Start at login",L"登录时启动"),settings_.start_at_login);
    auto tray=identify(check(tr(L"Show notification area icon",L"显示通知区域图标"),settings_.show_tray_icon),L"UncTray");
    auto language=combo(tr(L"Language (restart application)",L"语言（重启应用后生效）"),{L"system",L"en-US",L"zh-CN"},settings_.language=="zh-CN"?2:settings_.language=="en-US"?1:0);
    right.Children().Append(drives);right.Children().Append(login);right.Children().Append(tray);right.Children().Append(language);
    identify(root,L"UncRoot");identify(alias,L"UncAlias");identify(drives,L"UncDrives");identify(login,L"UncLogin");identify(language,L"LanguageChoice");

    auto split=identify(management_split(remote_card(left),remote_card(right),1040,0.9,1.1),L"UncManagementSplit");children.Append(split);

    auto row=panel(true);
    row.Children().Append(button(tr(L"Save and apply",L"保存并应用"),[=,this]{try{auto s=settings_;s.root=fs::path(u16(root.Text()));s.alias=u16(alias.Text());s.idle_seconds=number(idle,86400);s.max_idle_images=number(max,1024);s.cache_mib=number(memory,4096);s.total_cache_mib=number(total_memory,4096);s.include_drives=checked(drives);s.start_at_login=checked(login);s.show_tray_icon=checked(tray);s.language=selected_text(language);s.extra_shares=*extra;run([this,s,state](std::stop_token t){bool running=agent_running();s.save();if(running){stop_agent(t);start_agent(t);}return [this,s,state]{settings_=s;state.Text(agent_running()?tr(L"Running",L"运行中"):tr(L"Stopped",L"已停止"));};},tr(L"Applying settings",L"正在应用设置"));}catch(...){report(std::current_exception());}},L"ApplyUnc"));
    row.Children().Append(button(tr(L"Start",L"启动"),[this,state]{run([this,state](std::stop_token t){start_agent(t);return [this,state]{state.Text(tr(L"Running",L"运行中"));};},tr(L"Starting UNC agent",L"正在启动后台进程"));},L"StartUnc"));
    row.Children().Append(button(tr(L"Stop",L"停止"),[this,state]{run([this,state](std::stop_token t){stop_agent(t);return [this,state]{state.Text(tr(L"Stopped",L"已停止"));};},tr(L"Stopping UNC agent",L"正在停止后台进程"));},L"StopUnc"));
    page_actions_.Children().Append(row);
}
void MainWindow::about_page(){body_.Children().Append(label(tr(L"Settings and about",L"设置与关于"),24));auto appearance=panel();appearance.Children().Append(label(tr(L"Appearance",L"外观"),18));auto current_theme=identify(label(L""),L"CurrentTheme");auto theme_label=[this,current_theme](std::string_view value){current_theme.Text(value=="dark"?tr(L"Current appearance: Dark",L"当前外观：深色"):value=="light"?tr(L"Current appearance: Light",L"当前外观：浅色"):tr(L"Current appearance: System",L"当前外观：跟随系统"));};theme_label(settings_.theme);appearance.Children().Append(current_theme);std::vector<UIElement> themes;auto set_theme=[this,theme_label](std::string value){try{auto s=Settings::load();s.theme=std::move(value);s.save();settings_=s;LayoutRoot().RequestedTheme(s.theme=="dark"?ElementTheme::Dark:s.theme=="light"?ElementTheme::Light:ElementTheme::Default);theme_label(s.theme);}catch(...){report(std::current_exception());}};themes.push_back(button(tr(L"System",L"跟随系统"),[set_theme]{set_theme("system");},L"ThemeSystem"));themes.push_back(button(tr(L"Light",L"浅色"),[set_theme]{set_theme("light");},L"ThemeLight"));themes.push_back(button(tr(L"Dark",L"深色"),[set_theme]{set_theme("dark");},L"ThemeDark"));appearance.Children().Append(responsive_grid(themes,3,140));body_.Children().Append(remote_card(appearance));
    auto explorer=panel();explorer.Children().Append(label(tr(L"File Explorer integration",L"资源管理器集成"),18));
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
    explorer.Children().Append(remote_grid({register_menu,remove_menu},2,180));body_.Children().Append(remote_card(explorer));
    auto product=panel();product.Children().Append(label(L"WinArchiveFSPro",22));
    product.Children().Append(label(tr(L"Archive browser, filesystem image creator and remote filesystem manager.",L"压缩包浏览器、文件系统镜像创建工具与远程文件系统管理器。")));
    product.Children().Append(label(tr(L"Local archives are read-only. Remote connections can be writable or read-only according to their settings.",L"本地压缩包与镜像采用只读访问；远程连接的读写权限可单独配置。")));
    product.Children().Append(label(L"SquashFS · DwarFS · EROFS · ZIP · 7z · RAR · TAR · ISO · UDF"));
    product.Children().Append(label(L"WebDAV · S3 · FTP · FTPS · SFTP · SCP"));
    product.Children().Append(label(L"C++23 · WinUI 3 · WinFsp",12));
    auto runtime=button(tr(L"Check WinFsp runtime",L"检查 WinFsp 运行时"),[this]{try{status_.Text(text(winfsp_runtime_info()));}catch(...){report(std::current_exception());}},L"CheckRuntime");
    auto tools=button(tr(L"Open tools folder",L"打开工具目录"),[this]{try{open_in_explorer((application_directory()/L"tools").u16string());}catch(...){report(std::current_exception());}},L"OpenToolsDirectory");
    product.Children().Append(remote_grid({runtime,tools},2,180));body_.Children().Append(remote_card(product));
}

void MainWindow::apply_command_line(){try{int count=0;auto raw=CommandLineToArgvW(GetCommandLineW(),&count);if(!raw)return;struct Guard{LPWSTR* p;~Guard(){LocalFree(p);}}guard{raw};std::vector<fs::path> args;for(int i=1;i<count;++i)args.emplace_back(raw[i]);if(args.empty())return;if((args[0]==L"--pack-list"||args[0]==L"--server-paste-list")&&args.size()==2){auto list=fs::absolute(args[1]);if(fs::file_size(list)>16u<<20)throw std::runtime_error("selection list too large");std::ifstream in(list,std::ios::binary);if(!in)throw std::runtime_error("cannot read selection list");std::vector<char> bytes((std::istreambuf_iterator<char>(in)),{});if(bytes.size()%2||bytes.size()>16u<<20)throw std::runtime_error("invalid selection list");std::u16string name;for(size_t i=0;i<bytes.size();i+=2){auto ch=static_cast<char16_t>(static_cast<unsigned char>(bytes[i])|(static_cast<unsigned>(static_cast<unsigned char>(bytes[i+1]))<<8));if(ch)name+=ch;else if(!name.empty()){sources_.emplace_back(name);name.clear();}}if(!name.empty())throw std::runtime_error("invalid selection list");in.close();if(fs::equivalent(list.parent_path(),fs::temp_directory_path())&&list.filename().wstring().starts_with(L"wsq")){std::error_code ec;fs::remove(list,ec);}if(args[0]==L"--server-paste-list"){if(sources_.size()<2)throw std::invalid_argument("Invalid server paste selection");auto paths=std::move(sources_);sources_.clear();auto target=paths.front();paths.erase(paths.begin());run([this,target,paths=std::move(paths)](std::stop_token stop){paste_remote_files(target,paths,stop);return [this]{Close();};},tr(L"Copying on remote server",L"正在服务器上复制文件"));}else navigate(1);}else if(args[0]==L"--pack"&&args.size()>1){sources_.assign(args.begin()+1,args.end());navigate(1);}else if(args[0]==L"--batch-extract"&&args.size()>=3){std::vector<fs::path> images(args.begin()+2,args.end());extract_batch_gui(std::make_shared<BatchExtraction>(BatchExtraction{std::move(images),args[1],{},0}));}else if(args[0]==L"--unc"&&args.size()==2){open_image(args[1],3);}else if(args[0]==L"--eject"&&args.size()==2){auto d=args[1].u16string();run([this,d](std::stop_token){eject_volume(d);return [this]{Close();};},tr(L"Ejecting",L"正在弹出"));}else if(args.size()==1)open_image(args[0]);else if(args.size()==2&&(args[0]==L"--open"||args[0]==L"--mount"||args[0]==L"--extract"))open_image(args[1],args[0]==L"--mount"?1:args[0]==L"--extract"?2:0);else throw std::invalid_argument("invalid command line");}catch(...){report(std::current_exception());}}
}
