// SPDX-License-Identifier: GPL-3.0-only
#include "pch.h"
#include "MainWindow.xaml.h"
#include "archive_file_source.hpp"
#if __has_include("MainWindow.g.cpp")
#include "MainWindow.g.cpp"
#endif
#include <fstream>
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
TextBlock label(hstring const& content,double size=14){TextBlock t;t.Text(content);t.FontSize(size);t.TextWrapping(TextWrapping::Wrap);return t;}
Button button(hstring const& title,std::function<void()> action,std::wstring_view id={}){Button b;b.Content(box_value(title));if(!id.empty())AutomationProperties::SetAutomationId(b,hstring(id));b.Click([action=std::move(action)](auto const&,auto const&){action();});return b;}
TextBox box(hstring const& header,hstring const& value=L""){TextBox b;b.Header(box_value(header));b.Text(value);return b;}
CheckBox check(hstring const& title,bool enabled=false){CheckBox c;c.Content(box_value(title));c.IsChecked(enabled);return c;}
template<class T>T identify(T const& element,std::wstring_view id){AutomationProperties::SetAutomationId(element,hstring(id));return element;}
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
    try{AppWindow().Resize({1100,760});AppWindow().SetIcon(text((application_directory()/L"Assets"/L"app-icon.ico").u16string()));}catch(const hresult_error&){}
    auto root=LayoutRoot();root.RequestedTheme(settings_.theme=="dark"?ElementTheme::Dark:settings_.theme=="light"?ElementTheme::Light:ElementTheme::Default);root.Padding(Thickness{16,16,16,16});for(int i=0;i<3;++i){RowDefinition row;row.Height(i==1?GridLength{1,GridUnitType::Star}:GridLength{1,GridUnitType::Auto});root.RowDefinitions().Append(row);}
    auto heading=label(L"WinArchiveFSPro",21);root.Children().Append(heading);
    nav_host_=NavigationView();nav_host_.PaneDisplayMode(NavigationViewPaneDisplayMode::Auto);nav_host_.IsBackButtonVisible(NavigationViewBackButtonVisible::Collapsed);nav_host_.IsSettingsVisible(false);nav_host_.OpenPaneLength(184);nav_host_.CompactModeThresholdWidth(620);nav_host_.ExpandedModeThresholdWidth(990);
    const std::array<hstring,7> titles{tr(L"Browse",L"浏览"),tr(L"Create",L"创建"),tr(L"Mounted images",L"挂载管理"),tr(L"UNC access",L"UNC 访问"),tr(L"Tools and about",L"工具与关于"),tr(L"Devices",L"设备管理"),tr(L"Remote connections",L"远程连接")};
    const std::array<hstring,7> ids{L"NavBrowse",L"NavPack",L"NavMount",L"NavUnc",L"NavTools",L"NavDevices",L"NavRemote"};
    const std::array<Symbol,7> icons{Symbol::Folder,Symbol::Add,Symbol::Folder,Symbol::Link,Symbol::Setting,Symbol::Phone,Symbol::World};
    for(int i=0;i<7;++i){NavigationViewItem item;item.Content(box_value(titles[i]));item.Icon(SymbolIcon(icons[i]));item.Tag(box_value(i));identify(item,ids[i]);nav_items_[i]=item;nav_host_.MenuItems().Append(item);}
    nav_host_.SelectionChanged([this](auto const&,NavigationViewSelectionChangedEventArgs const& args){if(auto item=args.SelectedItem().try_as<NavigationViewItem>()){auto page=unbox_value<int>(item.Tag());if(page!=page_)navigate(page);}});
    Grid content;RowDefinition area;area.Height(GridLength{1,GridUnitType::Star});content.RowDefinitions().Append(area);RowDefinition actions;actions.Height(GridLength{1,GridUnitType::Auto});content.RowDefinitions().Append(actions);
    scroll_=ScrollViewer();scroll_.VerticalScrollBarVisibility(ScrollBarVisibility::Auto);identify(scroll_,L"PageScroll");body_=panel();body_.DragOver([this](auto const&,DragEventArgs const& args){if(!busy_&&(page_==0||page_==1)&&args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems()))args.AcceptedOperation(Windows::ApplicationModel::DataTransfer::DataPackageOperation::Copy);});body_.Drop([this](auto const&,DragEventArgs const& args){if(page_==0||page_==1)accept_drop(args,page_==1);});body_.Margin(Thickness{12,12,12,12});scroll_.Content(body_);content.Children().Append(scroll_);
    page_actions_=panel(true);page_actions_.Margin(Thickness{12,8,12,8});Grid::SetRow(page_actions_,1);content.Children().Append(page_actions_);
    nav_host_.Content(content);Grid::SetRow(nav_host_,1);root.Children().Append(nav_host_);
    auto footer=panel(true);progress_=ProgressRing();progress_.Width(20);progress_.Height(20);progress_.IsActive(false);progress_.Visibility(Visibility::Collapsed);footer.Children().Append(progress_);status_=identify(label(tr(L"Ready",L"就绪")),L"StatusText");cancel_=button(tr(L"Cancel",L"取消"),[this]{stop_.request_stop();});cancel_.IsEnabled(false);footer.Children().Append(cancel_);footer.Children().Append(status_);Grid::SetRow(footer,2);root.Children().Append(footer);
    mount_timer_=DispatcherQueue().CreateTimer();mount_timer_.Interval(std::chrono::seconds(1));mount_timer_.Tick([this](auto const&,auto const&){auto count=mounts_.size();std::erase_if(mounts_,[](auto& m){return !m->mounted();});if(count!=mounts_.size()&&!busy_){refresh_mounts();refresh_drive_choices();}if(!busy_)check_source();});mount_timer_.Start();
    Closed([this](auto const&,auto const&){closing_=true;stop_.request_stop();if(cancel_password_dialog_)cancel_password_dialog_();preview_stop_.request_stop();device_stop_.request_stop();mount_timer_.Stop();mounts_.clear();});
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
    status_.Text(tr(L"Source image removed or modified",L"源镜像已删除或修改"));
}
void MainWindow::report(std::exception_ptr error){try{if(error)std::rethrow_exception(error);}catch(const hresult_error& e){status_.Text(e.message());}catch(const std::exception& e){status_.Text(text(e.what()));}catch(...){status_.Text(tr(L"Operation failed",L"操作失败"));}}
fire_and_forget MainWindow::run(Task task,hstring message,std::function<void(std::exception_ptr)> on_error){auto lifetime=get_strong();if(busy_||closing_)co_return;busy_=true;stop_=std::stop_source();auto token=stop_.get_token();nav_host_.IsEnabled(false);scroll_.IsEnabled(false);page_actions_.IsHitTestVisible(false);progress_.Visibility(Visibility::Visible);progress_.IsActive(true);cancel_.IsEnabled(true);status_.Text(message);apartment_context ui;std::exception_ptr error;std::function<void()> finish;
    co_await resume_background();try{finish=task(token);}catch(...){error=std::current_exception();}try{co_await ui;}catch(...){co_return;}if(closing_)co_return;busy_=false;nav_host_.IsEnabled(true);scroll_.IsEnabled(true);page_actions_.IsHitTestVisible(true);progress_.IsActive(false);progress_.Visibility(Visibility::Collapsed);cancel_.IsEnabled(false);if(error){if(on_error&&!token.stop_requested()){try{on_error(error);}catch(...){report(std::current_exception());}}else report(error);co_return;}status_.Text(tr(L"Completed",L"已完成"));try{if(finish)finish();}catch(...){report(std::current_exception());}}
std::vector<fs::path> MainWindow::pick(bool folder,bool multi,bool save,bool archives){com_ptr<IFileDialog> dialog;if(save){auto value=create_instance<IFileSaveDialog>(CLSID_FileSaveDialog);dialog=value.as<IFileDialog>();}else dialog=create_instance<IFileOpenDialog>(CLSID_FileOpenDialog).as<IFileDialog>();DWORD flags=0;check_hresult(dialog->GetOptions(&flags));check_hresult(dialog->SetOptions(flags|FOS_FORCEFILESYSTEM|FOS_NOCHANGEDIR|(folder?FOS_PICKFOLDERS:0)|(multi?FOS_ALLOWMULTISELECT:0)));if(archives&&!folder&&!save){auto supported=tr(L"Supported archives and images",L"支持的存档和镜像");auto all=tr(L"All files",L"所有文件");COMDLG_FILTERSPEC types[]={{supported.c_str(),L"*.squashfs;*.sqfs;*.sfs;*.dwarfs;*.erofs;*.zip;*.zipx;*.7z;*.rar;*.tar;*.tgz;*.tbz;*.tbz2;*.txz;*.tzst;*.tlz;*.gz;*.bz2;*.xz;*.zst;*.lz4;*.lz;*.lzma;*.z;*.cpio;*.cab;*.iso;*.udf;*.ar;*.deb;*.lha;*.lzh;*.001"},{all.c_str(),L"*.*"}};check_hresult(dialog->SetFileTypes(2,types));}auto hr=dialog->Show(hwnd());if(hr==HRESULT_FROM_WIN32(ERROR_CANCELLED))return {};check_hresult(hr);std::vector<fs::path> result;auto append=[&](IShellItem* item){PWSTR p=nullptr;check_hresult(item->GetDisplayName(SIGDN_FILESYSPATH,&p));result.emplace_back(p);CoTaskMemFree(p);};if(multi){auto open=dialog.as<IFileOpenDialog>();com_ptr<IShellItemArray> items;check_hresult(open->GetResults(items.put()));DWORD n=0;check_hresult(items->GetCount(&n));for(DWORD i=0;i<n;++i){com_ptr<IShellItem> item;check_hresult(items->GetItemAt(i,item.put()));append(item.get());}}else{com_ptr<IShellItem> item;check_hresult(dialog->GetResult(item.put()));append(item.get());}return result;}
void MainWindow::navigate(int page){if(busy_||page<0||page>6)return;page_=page;++preview_revision_;preview_stop_.request_stop();device_stop_.request_stop();if(nav_host_.SelectedItem()!=nav_items_[page])nav_host_.SelectedItem(nav_items_[page]);body_.Children().Clear();page_actions_.Children().Clear();body_.AllowDrop(false);scroll_.ChangeView(nullptr,0.0,nullptr,true);try{switch(page){case 0:browser();break;case 1:creator();break;case 2:mount_page();break;case 3:unc_page();break;case 4:about_page();break;case 5:device_page();break;default:remote_page();}}catch(...){report(std::current_exception());}}
void MainWindow::browser(){
    auto children=body_.Children();children.Append(label(tr(L"Archive browser",L"存档浏览器"),24));
    image_summary_=identify(label(L""),L"ImageSummary");children.Append(image_summary_);
    auto commands=panel(true);
    commands.Children().Append(button(tr(L"Open archive",L"打开存档"),[this]{try{auto p=pick(false,false,false,true);if(!p.empty())open_image(p.front());}catch(...){report(std::current_exception());}},L"OpenImage"));
    auto recent=button(tr(L"Recent",L"最近打开"),[]{});MenuFlyout menu;for(auto& p:recent_images()){MenuFlyoutItem item;item.Text(text(p.u16string()));item.Click([this,p](auto const&,auto const&){open_image(p);});menu.Items().Append(item);}MenuFlyoutItem clear;clear.Text(tr(L"Clear history",L"清除历史记录"));clear.Click([this](auto const&,auto const&){try{clear_recent_images();navigate(0);}catch(...){report(std::current_exception());}});menu.Items().Append(clear);recent.Flyout(menu);commands.Children().Append(recent);
    close_button_=button(tr(L"Close",L"关闭"),[this]{archive_.reset();directory_.reset();image_.clear();refresh_entries();},L"CloseImage");
    commands.Children().Append(close_button_);
    auto passwords=button(tr(L"Passwords",L"存档密码"),[]{});
    MenuFlyout password_menu;
    MenuFlyoutItem unlock;unlock.Text(tr(L"Unlock archive",L"解锁存档"));identify(unlock,L"UnlockArchive");
    unlock.Click([this](auto const&,auto const&){unlock_archive();});password_menu.Items().Append(unlock);
    MenuFlyoutItem forget;forget.Text(tr(L"Forget saved password",L"删除已保存的密码"));identify(forget,L"ForgetArchivePassword");
    forget.Click([this](auto const&,auto const&){try{auto p=pick(false,false,false,true);if(!p.empty()){forget_archive_password(p.front());status_.Text(tr(L"Password removed",L"已删除密码"));}}catch(...){report(std::current_exception());}});
    password_menu.Items().Append(forget);passwords.Flyout(password_menu);commands.Children().Append(passwords);
    up_button_=button(tr(L"Up",L"上一级"),[this]{if(directory_)if(auto p=directory_->parent.lock()){directory_=p;refresh_entries();}},L"UpDirectory");
    commands.Children().Append(up_button_);
    commands.Children().Append(button(tr(L"Batch extract",L"批量提取"),[this]{try{
        auto images=pick(false,true,false,true);if(images.empty())return;auto destination=pick(true);if(destination.empty())return;auto output=destination.front();
        run([this,images,output](std::stop_token s){extract_batch(images,output,make_archive_opener(application_directory()),s);return [this,output]{status_.Text(text(output.u16string()));};},tr(L"Extracting archives",L"正在提取存档"));
    }catch(...){report(std::current_exception());}},L"BatchExtract"));children.Append(commands);
    auto mount_row=panel(true);drive_choice_=identify(combo(tr(L"Drive letter",L"盘符"),{tr(L"Automatic",L"自动")}),L"DriveChoice");drive_choice_.MinWidth(100);refresh_drive_choices();mount_row.Children().Append(drive_choice_);
    mount_button_=button(tr(L"Mount image",L"挂载镜像"),[this]{mount_image();},L"MountImage");accent(mount_button_);mount_row.Children().Append(mount_button_);
    verify_button_=button(tr(L"Verify",L"校验"),[this]{if(!archive_)return;auto tree=archive_;run([this,tree](std::stop_token s){auto r=tree->verify(s);return [this,r]{status_.Text(text(std::to_string(r.files)+" files / "+std::to_string(r.bytes)+" bytes"));};},tr(L"Verifying",L"正在校验"));},L"VerifyImage");
    mount_row.Children().Append(verify_button_);children.Append(mount_row);
    auto actions=panel(true);
    extract_selected_button_=button(tr(L"Extract selected",L"提取选中项"),[this]{extract(false);},L"ExtractSelected");
    extract_all_button_=button(tr(L"Extract all",L"全部提取"),[this]{extract(true);},L"ExtractAll");
    open_unc_button_=button(tr(L"Open UNC",L"打开 UNC"),[this]{if(!image_.empty()){auto p=image_;run([p](std::stop_token s){open_unc(p,s);return std::function<void()>{};},tr(L"Opening UNC path",L"正在打开 UNC 路径"));}},L"OpenUnc");
    copy_unc_button_=button(tr(L"Copy UNC path",L"复制 UNC 路径"),[this]{try{if(image_.empty())return;Windows::ApplicationModel::DataTransfer::DataPackage data;data.SetText(text(Settings::load().unc_path(image_)));Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(data);}catch(...){report(std::current_exception());}},L"CopyUnc");
    for(auto const& b:{extract_selected_button_,extract_all_button_,open_unc_button_,copy_unc_button_})actions.Children().Append(b);
    page_actions_.Children().Append(actions);
    address_=identify(box(tr(L"Archive path",L"存档内路径")),L"ArchivePath");address_.KeyDown([this](auto const&,Microsoft::UI::Xaml::Input::KeyRoutedEventArgs const& e){if(e.Key()==Windows::System::VirtualKey::Enter&&archive_){try{auto node=archive_->find(u16(address_.Text()));if(node)node=archive_->resolve_link(node);if(!node||node->info.kind!=FileKind::directory)throw std::runtime_error("directory not found");directory_=node;refresh_entries();}catch(...){report(std::current_exception());}}});children.Append(address_);
    filter_=identify(box(tr(L"Filter by name",L"按名称筛选")),L"FileFilter");filter_.TextChanged([this](auto const&,auto const&){if(!busy_)refresh_entries();});
    Grid search_row;search_row.ColumnSpacing(8);ColumnDefinition search_text;search_text.Width(GridLength{1,GridUnitType::Star});search_row.ColumnDefinitions().Append(search_text);ColumnDefinition search_action;search_action.Width(GridLength{1,GridUnitType::Auto});search_row.ColumnDefinitions().Append(search_action);
    search_row.Children().Append(filter_);search_button_=button(tr(L"Search subfolders",L"搜索子目录"),[this]{search_subtree();},L"SearchSubtree");search_button_.VerticalAlignment(VerticalAlignment::Bottom);Grid::SetColumn(search_button_,1);search_row.Children().Append(search_button_);children.Append(search_row);
    Grid files;files.ColumnSpacing(12);
    ColumnDefinition list_column;list_column.Width(GridLength{3,GridUnitType::Star});files.ColumnDefinitions().Append(list_column);
    ColumnDefinition preview_column;preview_column.Width(GridLength{2,GridUnitType::Star});files.ColumnDefinitions().Append(preview_column);
    entries_=identify(ListView(),L"FileList");entries_.Height(204);entries_.SelectionMode(ListViewSelectionMode::Single);entries_.SelectionChanged([this](auto const&,auto const&){if(!busy_){update_browser_buttons();preview_selected();}});entries_.DoubleTapped([this](auto const&,auto const&){try{auto i=entries_.SelectedIndex();if(i>=0&&static_cast<size_t>(i)<visible_.size()&&archive_){auto node=archive_->resolve_link(visible_[i]);if(node&&node->info.kind==FileKind::directory){directory_=node;refresh_entries();}}}catch(...){report(std::current_exception());}});files.Children().Append(entries_);
    preview_=identify(box(tr(L"Preview / metadata",L"预览及属性")),L"FilePreview");preview_.AcceptsReturn(true);preview_.IsReadOnly(true);preview_.TextWrapping(TextWrapping::Wrap);preview_.Height(204);Grid::SetColumn(preview_,1);files.Children().Append(preview_);children.Append(files);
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
void MainWindow::refresh_entries(){if(!entries_||page_!=0)return;++preview_revision_;preview_stop_.request_stop();entries_.Items().Clear();visible_.clear();if(preview_)preview_.Text(L"");update_browser_buttons();if(!archive_||!directory_){address_.Text(L"");image_summary_.Text(tr(L"Open a read-only filesystem image",L"打开只读文件系统镜像"));return;}try{auto info=archive_->info();image_summary_.Text(text(image_.u16string()+u" · "+to_utf16(format_name(info.format))+u" · "+to_utf16(std::to_string(info.image_size))+u" B"));std::u16string path;for(auto p=directory_;p&&p->parent.lock();p=p->parent.lock())path=u"\\"+p->windows_name+path;address_.Text(text(path.empty()?u"\\":path));auto filter=lower(std::wstring(filter_.Text()));for(auto& n:archive_->children(directory_)){auto name=text(display_name(n));if(!filter.empty()&&lower(std::wstring(name)).find(filter)==std::wstring::npos&&lower(std::wstring(text(n->windows_name))).find(filter)==std::wstring::npos)continue;visible_.push_back(n);auto suffix=n->info.kind==FileKind::directory?tr(L"  [Folder]",L"  [文件夹]"):n->info.kind==FileKind::symlink?tr(L"  [Link]",L"  [符号链接]"):n->info.kind==FileKind::special?tr(L"  [Special]",L"  [特殊文件]"):text("  "+std::to_string(n->info.size)+" B");entries_.Items().Append(box_value(hstring(std::wstring(name)+std::wstring(suffix))));}}catch(...){report(std::current_exception());}}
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
            auto message=result.truncated?tr(L"+ results; refine the search",L" 个以上结果，请缩小搜索范围"):tr(L" results",L" 个搜索结果");
            status_.Text(hstring(std::wstring(count)+std::wstring(message)));
        };
    },tr(L"Searching subfolders",L"正在搜索子目录"));
}
fire_and_forget MainWindow::preview_selected(){
    auto lifetime=get_strong();preview_stop_.request_stop();preview_stop_=std::stop_source();auto token=preview_stop_.get_token();auto revision=++preview_revision_;auto i=entries_.SelectedIndex();if(!preview_)co_return;if(!archive_||i<0||static_cast<size_t>(i)>=visible_.size()){preview_.Text(L"");co_return;}auto node=visible_[i];auto tree=archive_;auto heading=display_name(node)+to_utf16("\n"+std::to_string(node->info.size)+" B\n");preview_.Text(text(heading));if(node->info.kind==FileKind::special){preview_.Text(hstring(std::wstring(text(heading))+std::wstring(tr(L"\nSpecial filesystem object; no byte stream is exposed.",L"\n特殊文件系统对象，不提供数据流。"))));co_return;}if(node->info.kind!=FileKind::regular&&node->info.kind!=FileKind::symlink)co_return;
    apartment_context ui;std::u16string value;std::exception_ptr error;co_await resume_background();try{if(node->info.kind==FileKind::symlink){auto target=tree->read_link(node);value=u"→ "+to_utf16(target);}else{std::vector<std::byte> bytes(static_cast<size_t>(std::min<uint64_t>(node->info.size,4096)));auto n=tree->read(node,0,bytes,token);std::string content;if(n)content.assign(reinterpret_cast<const char*>(bytes.data()),n);try{if(content.find('\0')!=std::string::npos)throw std::runtime_error("binary");value=to_utf16(content);}catch(...){std::ostringstream out;out<<std::hex<<std::setfill('0');for(size_t k=0;k<n;++k){out<<std::setw(2)<<std::to_integer<unsigned>(bytes[k])<<((k%16==15)?'\n':' ');}value=to_utf16(out.str());}}}catch(...){error=std::current_exception();}try{co_await ui;}catch(...){co_return;}if(closing_||page_!=0||revision!=preview_revision_||token.stop_requested())co_return;if(error){report(error);co_return;}preview_.Text(text(heading+u"\n"+value));
}
fire_and_forget MainWindow::accept_drop(DragEventArgs args,bool create){auto lifetime=get_strong();auto deferral=args.GetDeferral();try{if(!busy_&&!closing_&&args.DataView().Contains(Windows::ApplicationModel::DataTransfer::StandardDataFormats::StorageItems())){auto items=co_await args.DataView().GetStorageItemsAsync();if(!closing_&&!busy_){std::vector<fs::path> paths;for(auto item:items)if(!item.Path().empty())paths.emplace_back(u16(item.Path()));if(create){for(auto& p:paths)if(std::find(sources_.begin(),sources_.end(),p)==sources_.end())sources_.push_back(p);refresh_sources();}else if(!paths.empty())open_image(paths.front());}}}catch(...){if(!closing_)report(std::current_exception());}deferral.Complete();}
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
fire_and_forget MainWindow::unlock_archive_path(fs::path path,int mode,std::u16string drive,bool rejected,fs::path resume_path){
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
        dialog.XamlRoot(root.XamlRoot());
        auto result=co_await dialog.ShowAsync();
        input.Password(L"");busy_=false;cancel_password_dialog_={};
        if(closing_)co_return;
        if(result==ContentDialogResult::Primary)open_image(resume_path.empty()?std::move(path):std::move(resume_path),mode,std::move(drive));
        else status_.Text(tr(L"Archive opening cancelled",L"已取消打开存档"));
    }catch(...){busy_=false;cancel_password_dialog_={};if(!closing_)report(std::current_exception());}
}
void MainWindow::open_image(fs::path path,int mode,std::u16string drive){
    auto opener=make_archive_source_opener(application_directory());
    run([this,path,mode,drive,opener](std::stop_token stop)->std::function<void()>{
        auto source=open_archive_path_source(path,opener,SourcePolicy::transient_handle);
        if(mode==3){
            auto format=detect_format(*source);
            if(format==ArchiveFormat::zip||format==ArchiveFormat::seven_zip||format==ArchiveFormat::rar||source->has_archive_volumes()){
                auto tree=opener(source);tree->check_password(stop);
            }
            source.reset();
            open_unc(path,stop);return [this]{Close();};
        }
        auto tree=opener(std::move(source));tree->check_password(stop);
        if(stop.stop_requested())throw std::runtime_error("cancelled");
        return [this,path,tree,mode,drive]{
            image_=path;archive_=tree;directory_=tree->root();remember_image(path);navigate(0);
            if(mode==1){if(drive.empty())mount_image();else mount_path(path,drive);}
            if(mode==2)extract(true);
        };
    },mode==3?tr(L"Opening UNC path",L"正在打开 UNC 路径"):tr(L"Opening image",L"正在打开镜像"),
        [this,path,mode,drive](std::exception_ptr error){open_error(path,mode,drive,error);});
}
void MainWindow::extract(bool all){try{if(!archive_)return;auto index=entries_.SelectedIndex();auto node=all?archive_->root():(index>=0&&static_cast<size_t>(index)<visible_.size()?visible_[index]:Node{});if(!node)return;auto p=pick(true);if(p.empty())return;auto destination=p.front()/(all?image_.stem():fs::path(node->windows_name));auto tree=archive_;run([tree,node,destination](std::stop_token s){tree->extract(node,destination,s);return std::function<void()>{};},tr(L"Extracting",L"正在提取"));}catch(...){report(std::current_exception());}}
void MainWindow::refresh_drive_choices(){if(!drive_choice_)return;auto old=drive_choice_.SelectedIndex()>0?u16(unbox_value<hstring>(drive_choice_.SelectedItem())):std::u16string{};drive_choice_.Items().Clear();drive_choice_.Items().Append(box_value(tr(L"Automatic",L"自动")));auto mask=GetLogicalDrives();int choice=0;for(int i=25;i>=3;--i)if(!(mask&(1u<<i))){std::u16string name{static_cast<char16_t>(u'A'+i),u':'};drive_choice_.Items().Append(box_value(text(name)));if(name==old)choice=static_cast<int>(drive_choice_.Items().Size())-1;}drive_choice_.SelectedIndex(choice);}
void MainWindow::mount_image(){if(image_.empty())return;std::u16string drive;if(drive_choice_&&drive_choice_.SelectedIndex()>0)drive=u16(unbox_value<hstring>(drive_choice_.SelectedItem()));mount_path(image_,drive);}
void MainWindow::mount_path(fs::path path,std::u16string drive){run([this,path,drive](std::stop_token s){if(s.stop_requested())throw std::runtime_error("cancelled");auto m=std::make_shared<MountedVolume>(path,application_directory(),drive);if(s.stop_requested())throw std::runtime_error("cancelled");return [this,m]{mounts_.push_back(m);status_.Text(text(m->drive()));refresh_mounts();refresh_drive_choices();};},tr(L"Mounting read-only volume",L"正在挂载只读卷"),[this,path,drive](std::exception_ptr error){open_error(path,1,drive,error);});}
void MainWindow::refresh_sources(){if(!source_list_||page_!=1)return;source_list_.Items().Clear();for(auto& p:sources_)source_list_.Items().Append(box_value(text(p.u16string())));}
void MainWindow::creator(){auto children=body_.Children();children.Append(label(tr(L"Create archive",L"创建存档"),24));auto tools=panel(true);auto append=[this](bool folder){try{auto selected=pick(folder,true);for(auto& p:selected)if(std::find(sources_.begin(),sources_.end(),p)==sources_.end())sources_.push_back(p);refresh_sources();}catch(...){report(std::current_exception());}};tools.Children().Append(button(tr(L"Add files",L"添加文件"),[append]{append(false);}));tools.Children().Append(button(tr(L"Add folders",L"添加文件夹"),[append]{append(true);}));tools.Children().Append(button(tr(L"Remove",L"移除"),[this]{std::vector<fs::path> selected;for(auto item:source_list_.SelectedItems())selected.emplace_back(u16(unbox_value<hstring>(item)));std::erase_if(sources_,[&](auto& p){return std::find(selected.begin(),selected.end(),p)!=selected.end();});refresh_sources();}));tools.Children().Append(button(tr(L"Clear",L"清空"),[this]{sources_.clear();refresh_sources();}));children.Append(tools);source_list_=identify(ListView(),L"SourceList");source_list_.SelectionMode(ListViewSelectionMode::Multiple);source_list_.Height(100);body_.AllowDrop(true);children.Append(source_list_);refresh_sources();
    auto format=combo(tr(L"Format",L"格式"),{L"SquashFS",L"DwarFS",L"EROFS"});auto preset=combo(tr(L"Compression preset",L"压缩预设"),{tr(L"1 — Store",L"1 — 存储"),tr(L"2 — Fastest",L"2 — 最快"),tr(L"3 — Fast",L"3 — 快速"),tr(L"4 — Balanced",L"4 — 均衡"),tr(L"5 — High",L"5 — 高压缩"),tr(L"6 — Very high",L"6 — 很高"),tr(L"7 — Maximum",L"7 — 最大"),tr(L"8 — Extreme",L"8 — 极限")},3);identify(format,L"ImageFormat");identify(preset,L"CompressionPreset");Grid choices;choices.ColumnSpacing(12);for(int i=0;i<2;++i){ColumnDefinition col;col.Width(GridLength{1,GridUnitType::Star});choices.ColumnDefinitions().Append(col);}choices.Children().Append(format);Grid::SetColumn(preset,1);choices.Children().Append(preset);children.Append(choices);auto separate=identify(check(tr(L"Create a separate archive for each source",L"将每个源文件或目录分别创建为一个存档")),L"SeparateArchives");children.Append(separate);auto output=identify(box(tr(L"Output image",L"输出镜像")),L"PackOutput");if(!sources_.empty()){auto first=sources_.front();output.Text(text((first.parent_path()/(sources_.size()==1?first.stem():fs::path(L"archive"))).u16string()));}Grid output_row;output_row.ColumnSpacing(8);ColumnDefinition path_column;path_column.Width(GridLength{1,GridUnitType::Star});output_row.ColumnDefinitions().Append(path_column);ColumnDefinition pick_column;pick_column.Width(GridLength{1,GridUnitType::Auto});output_row.ColumnDefinitions().Append(pick_column);output_row.Children().Append(output);auto choose_output=button(tr(L"Choose output",L"选择输出路径"),[this,output,separate]{try{auto p=checked(separate)?pick(true):pick(false,false,true);if(!p.empty())output.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"ChooseOutput");choose_output.VerticalAlignment(VerticalAlignment::Bottom);Grid::SetColumn(choose_output,1);output_row.Children().Append(choose_output);children.Append(output_row);
    auto update_output=[this,output,separate]{bool batch=checked(separate);output.Header(box_value(batch?tr(L"Output directory",L"输出目录"):tr(L"Output image",L"输出镜像")));if(!sources_.empty()){auto first=sources_.front();output.Text(text((batch?first.parent_path():first.parent_path()/(sources_.size()==1?first.stem():fs::path(L"archive"))).u16string()));}else output.Text(L"");};
    separate.Checked([update_output](auto const&,auto const&){update_output();});separate.Unchecked([update_output](auto const&,auto const&){update_output();});
    auto advanced=panel();Expander exp;identify(exp,L"AdvancedParameters");exp.Header(box_value(tr(L"Advanced options",L"高级选项")));exp.Content(advanced);children.Append(exp);auto codec=combo(tr(L"Codec",L"压缩算法"),{L"zstd"});auto block=combo(tr(L"Block / cluster size",L"块大小"),{L"128 KiB"});auto block_sizes=std::make_shared<std::vector<unsigned>>();auto level=numeric(tr(L"Compression level",L"压缩级别"),-131072,109);auto workers=numeric(tr(L"Workers (0 = automatic)",L"工作线程（0 = 自动）"),0,1024,0);auto memory=numeric(tr(L"Memory limit (MiB; empty = automatic)",L"内存限制（MiB，空值为自动）"),64,UINT_MAX);auto timestamp=numeric(tr(L"Fixed Unix timestamp (optional)",L"固定 Unix 时间戳（可选）"),0,UINT_MAX);auto custom=identify(check(tr(L"Override preset options",L"自定义预设参数")),L"OverridePreset");auto flags=panel();std::vector<CheckBox> checks;for(auto title:{tr(L"Disable fragments",L"禁用片段"),tr(L"Always use fragments",L"始终使用片段"),tr(L"Disable deduplication",L"禁用去重"),tr(L"Disable sparse files",L"禁用稀疏文件"),tr(L"Disable xattrs",L"禁用扩展属性"),tr(L"Force root ownership",L"所有者设为 root"),tr(L"Disable export table",L"禁用导出表"),tr(L"Do not compress data",L"不压缩数据"),tr(L"Do not compress inodes",L"不压缩 inode"),tr(L"Do not compress fragments",L"不压缩片段"),tr(L"Keep source directory",L"保留源目录"),tr(L"LZ4 high compression",L"LZ4 高压缩"),tr(L"EROFS fragments",L"EROFS 片段"),tr(L"EROFS deduplication",L"EROFS 去重")}){auto c=check(title);checks.push_back(c);flags.Children().Append(c);}auto dictionary=box(tr(L"XZ dictionary (e.g. 100%, 256K)",L"XZ 字典大小（如 100%、256K）"));auto filters=panel();filters.Children().Append(label(tr(L"XZ BCJ filters",L"XZ BCJ 过滤器")));const std::array<std::string,6> bcj_names{"x86","arm","armthumb","powerpc","sparc","ia64"};std::vector<CheckBox> bcj_checks;for(auto const& name:bcj_names){auto c=check(text(name));bcj_checks.push_back(c);filters.Children().Append(c);}auto gzip_window=numeric(tr(L"Gzip window",L"Gzip 窗口"),8,15);auto lzo=combo(tr(L"LZO algorithm",L"LZO 算法"),{L"",L"lzo1x_1",L"lzo1x_1_11",L"lzo1x_1_12",L"lzo1x_1_15",L"lzo1x_999"});auto excludes=box(tr(L"Exclude file",L"排除列表文件"));auto choose_excludes=button(tr(L"Choose exclusion file",L"选择排除列表"),[this,excludes]{try{auto paths=pick(false);if(!paths.empty())excludes.Text(text(paths.front().u16string()));}catch(...){report(std::current_exception());}});for(auto e:std::vector<UIElement>{custom,codec,block,level,workers,memory,timestamp,flags,dictionary,filters,gzip_window,lzo,excludes,choose_excludes})advanced.Children().Append(e);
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
    auto create_button=button(tr(L"Create image",L"创建镜像"),[=,this]{try{auto f=static_cast<ArchiveFormat>(format.SelectedIndex());auto p=static_cast<CompressionPreset>(preset.SelectedIndex()+1);auto options=CreationOptions::for_preset(f,p);options.workers=number(workers,1024);options.memory_mib=f==ArchiveFormat::erofs?std::nullopt:optional_number(memory,UINT_MAX);options.timestamp=f==ArchiveFormat::dwarfs?std::nullopt:optional_number(timestamp,UINT_MAX);if(checked(custom)){options.codec=selected_text(codec);if(block.SelectedIndex()<0||static_cast<size_t>(block.SelectedIndex())>=block_sizes->size())throw std::invalid_argument("invalid block size");options.block_size=block_sizes->at(static_cast<size_t>(block.SelectedIndex()));options.level=level.Visibility()==Visibility::Visible?signed_number(level,-131072,109):std::nullopt;options.no_fragments=checked(checks[0]);options.always_fragments=checked(checks[1]);options.no_duplicates=checked(checks[2]);options.no_sparse=checked(checks[3]);options.no_xattrs=checked(checks[4]);options.all_root=checked(checks[5]);options.no_exports=checked(checks[6]);options.no_data_compression=checked(checks[7]);options.no_inode_compression=checked(checks[8]);options.no_fragment_compression=checked(checks[9]);options.keep_directory=checked(checks[10]);options.lz4_high_compression=f==ArchiveFormat::squashfs&&options.codec=="lz4"&&checked(checks[11]);options.fragments=f==ArchiveFormat::erofs&&options.codec!="none"&&checked(checks[12]);options.deduplicate=f==ArchiveFormat::erofs&&options.codec!="none"&&checked(checks[13]);options.xz_dictionary.clear();options.xz_filters.clear();options.gzip_window.reset();options.lzo_algorithm.clear();if(f==ArchiveFormat::squashfs){if(options.codec=="xz"){options.xz_dictionary=to_utf8(u16(dictionary.Text()));for(std::size_t i=0;i<bcj_checks.size();++i)if(checked(bcj_checks[i])){if(!options.xz_filters.empty())options.xz_filters+=',';options.xz_filters+=bcj_names[i];}}if(options.codec=="gzip")options.gzip_window=signed_number(gzip_window,8,15);if(options.codec=="lzo"){options.lzo_algorithm=selected_text(lzo);if(!options.lzo_algorithm.empty()&&options.lzo_algorithm!="lzo1x_999")options.level.reset();}if(!excludes.Text().empty())options.exclude_file=fs::path(u16(excludes.Text()));}options.extreme=false;}auto dest=fs::path(u16(output.Text()));if(dest.empty())throw std::invalid_argument("choose output image");const bool batch=checked(separate);if(!batch&&dest.extension().empty())dest+=f==ArchiveFormat::squashfs?L".squashfs":f==ArchiveFormat::dwarfs?L".dwarfs":L".erofs";auto input=sources_;auto dispatcher=DispatcherQueue();auto weak=get_weak();run([this,input,dest,options,dispatcher,weak,batch](std::stop_token s){auto app=application_directory();auto log=[dispatcher,weak](std::string_view line){auto message=text(line);dispatcher.TryEnqueue([weak,message]{if(auto strong=weak.get())strong->status_.Text(message);});};ImageCreator creator(app/L"tools",app);if(batch)creator.create_batch(input,dest,options,log,s);else creator.create(input,dest,options,log,s);return [this,dest]{status_.Text(text(dest.u16string()));};},tr(L"Creating archive",L"正在创建存档"));}catch(...){report(std::current_exception());}},L"CreateImage");accent(create_button);page_actions_.Children().Append(create_button);page_actions_.Children().Append(button(tr(L"Reset options",L"恢复默认设置"),[preset,custom,update]{custom.IsChecked(false);preset.SelectedIndex(3);update();},L"ResetPack"));}
void MainWindow::refresh_mounts(){
    if(!mount_list_||page_!=2)return;
    mount_list_.Items().Clear();for(auto& m:mounts_)mount_list_.Items().Append(box_value(text(m->drive()+u"   "+m->source().u16string())));
    mount_empty_.Visibility(mounts_.empty()?Visibility::Visible:Visibility::Collapsed);
    mount_open_button_.IsEnabled(false);mount_eject_button_.IsEnabled(false);
}
void MainWindow::mount_page(){
    body_.Children().Append(label(tr(L"Mounted images",L"挂载管理"),24));auto actions=panel(true);
    drive_choice_=identify(combo(tr(L"Drive letter",L"盘符"),{tr(L"Automatic",L"自动")}),L"DriveChoice");refresh_drive_choices();actions.Children().Append(drive_choice_);
    auto mount=button(tr(L"Mount image",L"挂载镜像"),[this]{try{auto p=pick(false,false,false,true);if(!p.empty())mount_path(p.front(),drive_choice_.SelectedIndex()>0?u16(unbox_value<hstring>(drive_choice_.SelectedItem())):std::u16string{});}catch(...){report(std::current_exception());}},L"MountOtherImage");accent(mount);actions.Children().Append(mount);
    mount_open_button_=button(tr(L"Open",L"打开"),[this]{auto i=mount_list_.SelectedIndex();if(i>=0&&static_cast<size_t>(i)<mounts_.size())try{open_in_explorer(mounts_[i]->drive()+u"\\");}catch(...){report(std::current_exception());}},L"OpenMountedImage");
    mount_eject_button_=button(tr(L"Eject",L"弹出"),[this]{auto i=mount_list_.SelectedIndex();if(i<0||static_cast<size_t>(i)>=mounts_.size())return;auto m=mounts_[i];run([this,m](std::stop_token){m->unmount();return [this,m]{std::erase(mounts_,m);refresh_mounts();};},tr(L"Ejecting",L"正在弹出"));},L"UnmountImage");
    actions.Children().Append(mount_open_button_);actions.Children().Append(mount_eject_button_);body_.Children().Append(actions);
    mount_empty_=identify(label(tr(L"No images are mounted. Select Mount image to open an archive.",L"当前没有已挂载的镜像。请选择“挂载镜像”以打开存档。")),L"MountEmpty");body_.Children().Append(mount_empty_);
    mount_list_=identify(ListView(),L"MountedList");mount_list_.Height(350);
    mount_list_.SelectionChanged([this](auto const&,auto const&){auto i=mount_list_.SelectedIndex();bool valid=i>=0&&static_cast<size_t>(i)<mounts_.size();mount_open_button_.IsEnabled(valid);mount_eject_button_.IsEnabled(valid);});
    body_.Children().Append(mount_list_);refresh_mounts();
}
void MainWindow::unc_page(){auto children=body_.Children();children.Append(label(tr(L"UNC access",L"UNC 访问"),24));try{settings_=Settings::load();}catch(...){report(std::current_exception());}auto state=identify(label(agent_running()?tr(L"Running",L"运行中"):tr(L"Stopped",L"已停止")),L"UncStatus");children.Append(state);if(!image_.empty()){try{auto unc=Settings::load().unc_path(image_);auto target=identify(box(tr(L"Current image path",L"当前镜像路径"),text(unc)),L"UncImagePath");target.IsReadOnly(true);children.Append(target);auto links=panel(true);links.Children().Append(button(tr(L"Copy UNC path",L"复制 UNC 路径"),[this,unc]{try{Windows::ApplicationModel::DataTransfer::DataPackage d;d.SetText(text(unc));Windows::ApplicationModel::DataTransfer::Clipboard::SetContent(d);}catch(...){report(std::current_exception());}},L"CopyUnc"));links.Children().Append(button(tr(L"Open UNC",L"打开 UNC"),[this]{auto image=image_;run([image](std::stop_token s){open_unc(image,s);return std::function<void()>{};},tr(L"Opening UNC path",L"正在打开 UNC 路径"));},L"OpenUnc"));children.Append(links);}catch(...){}}auto root=box(tr(L"Source directory",L"源目录"),text(settings_.root.u16string()));auto alias=box(tr(L"Share name",L"共享名称"),text(settings_.alias));auto idle=numeric(tr(L"Idle timeout (seconds)",L"空闲超时（秒）"),0,86400,settings_.idle_seconds);auto max=numeric(tr(L"Maximum idle images",L"最大空闲镜像数"),0,1024,settings_.max_idle_images);auto memory=numeric(tr(L"Cache per image (MiB)",L"每个镜像的缓存（MiB）"),0,4096,settings_.cache_mib);auto total_memory=numeric(tr(L"Total decoded-data cache (MiB)",L"解压数据缓存总容量（MiB）"),0,4096,settings_.total_cache_mib);auto drives=check(tr(L"Expose local and mapped drives",L"公开本地和映射的驱动器"),settings_.include_drives);auto login=check(tr(L"Start at login",L"登录时启动"),settings_.start_at_login);auto tray=identify(check(tr(L"Show notification area icon",L"显示通知区域图标"),settings_.show_tray_icon),L"UncTray");auto language=combo(tr(L"Language (restart application)",L"语言（重启应用后生效）"),{L"system",L"en-US",L"zh-CN"},settings_.language=="zh-CN"?2:settings_.language=="en-US"?1:0);Grid root_row;root_row.ColumnSpacing(8);ColumnDefinition root_column;root_column.Width(GridLength{1,GridUnitType::Star});root_row.ColumnDefinitions().Append(root_column);ColumnDefinition browse_column;browse_column.Width(GridLength{1,GridUnitType::Auto});root_row.ColumnDefinitions().Append(browse_column);root_row.Children().Append(root);auto browse_root=button(tr(L"Browse",L"浏览"),[this,root]{try{auto p=pick(true);if(!p.empty())root.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}},L"BrowseUncRoot");browse_root.VerticalAlignment(VerticalAlignment::Bottom);Grid::SetColumn(browse_root,1);root_row.Children().Append(browse_root);children.Append(root_row);children.Append(alias);
    auto alias_editor=panel();
    auto extra=std::make_shared<std::vector<LocalAlias>>(settings_.extra_shares);
    auto list=identify(ListView(),L"ExtraShareList");list.Height(120);alias_editor.Children().Append(list);
    auto refresh=[list,extra]{list.Items().Clear();for(auto const& item:*extra)list.Items().Append(box_value(text(item.name+u"  ·  "+item.root.u16string())));};refresh();
    auto name=identify(box(tr(L"Alias",L"别名")),L"ExtraShareName");auto path=identify(box(tr(L"Directory",L"目录")),L"ExtraSharePath");
    alias_editor.Children().Append(name);alias_editor.Children().Append(path);
    auto extra_actions=panel(true);
    extra_actions.Children().Append(button(tr(L"Browse",L"浏览"),[this,path]{try{auto p=pick(true);if(!p.empty())path.Text(text(p.front().u16string()));}catch(...){report(std::current_exception());}}));
    extra_actions.Children().Append(button(tr(L"Add alias",L"添加别名"),[this,extra,name,path,refresh,alias,root]{try{
        auto n=u16(name.Text());auto p=fs::path(u16(path.Text()));auto duplicate=[&](std::u16string_view other){WindowsNameLess less;return !less(other,n)&&!less(n,other);};
        if(n.empty()||n.size()>64||n.find_first_of(u"\\/:*\"?<>| ")!=std::u16string::npos||n==u"."||n==u".."||n.back()==u'.'||duplicate(u"UNC")||duplicate(u"mtp")||duplicate(u"adb")||duplicate(u"adb.r")||duplicate(u16(alias.Text()))||p.empty()||!p.is_absolute()||extra->size()>=64||std::any_of(extra->begin(),extra->end(),[&](auto const& item){return duplicate(item.name);}))throw std::invalid_argument("invalid or duplicate directory alias");
        extra->push_back({std::move(n),std::move(p)});name.Text(L"");path.Text(L"");refresh();status_.Text(tr(L"Directory alias added. Save and apply to activate it.",L"已添加目录别名，请保存并应用。"));
    }catch(...){report(std::current_exception());}},L"AddExtraShare"));
    extra_actions.Children().Append(button(tr(L"Remove alias",L"删除别名"),[extra,list,refresh]{auto i=list.SelectedIndex();if(i>=0&&static_cast<std::size_t>(i)<extra->size()){extra->erase(extra->begin()+i);refresh();}},L"RemoveExtraShare"));alias_editor.Children().Append(extra_actions);
    auto alias_expander=identify(Expander(),L"ExtraShareEditor");alias_expander.Header(box_value(tr(L"Additional directory aliases",L"其他目录别名")));alias_expander.Content(alias_editor);children.Append(alias_expander);
Grid limits;limits.ColumnSpacing(12);for(int i=0;i<3;++i){ColumnDefinition col;col.Width(GridLength{1,GridUnitType::Star});limits.ColumnDefinitions().Append(col);}limits.Children().Append(idle);Grid::SetColumn(max,1);limits.Children().Append(max);Grid::SetColumn(memory,2);limits.Children().Append(memory);children.Append(limits);children.Append(total_memory);children.Append(drives);children.Append(login);children.Append(tray);children.Append(language);
    identify(root,L"UncRoot");identify(alias,L"UncAlias");identify(drives,L"UncDrives");identify(login,L"UncLogin");identify(language,L"LanguageChoice");auto row=panel(true);row.Children().Append(button(tr(L"Save and apply",L"保存并应用"),[=,this]{try{auto s=settings_;s.root=fs::path(u16(root.Text()));s.alias=u16(alias.Text());s.idle_seconds=number(idle,86400);s.max_idle_images=number(max,1024);s.cache_mib=number(memory,4096);s.total_cache_mib=number(total_memory,4096);s.include_drives=checked(drives);s.start_at_login=checked(login);s.show_tray_icon=checked(tray);s.language=selected_text(language);s.extra_shares=*extra;run([this,s,state](std::stop_token t){bool running=agent_running();s.save();if(running){stop_agent(t);start_agent(t);}return [this,s,state]{settings_=s;state.Text(agent_running()?tr(L"Running",L"运行中"):tr(L"Stopped",L"已停止"));};},tr(L"Applying settings",L"正在应用设置"));}catch(...){report(std::current_exception());}},L"ApplyUnc"));row.Children().Append(button(tr(L"Start",L"启动"),[this,state]{run([this,state](std::stop_token t){start_agent(t);return [this,state]{state.Text(tr(L"Running",L"运行中"));};},tr(L"Starting UNC agent",L"正在启动后台进程"));},L"StartUnc"));row.Children().Append(button(tr(L"Stop",L"停止"),[this,state]{run([this,state](std::stop_token t){stop_agent(t);return [this,state]{state.Text(tr(L"Stopped",L"已停止"));};},tr(L"Stopping UNC agent",L"正在停止后台进程"));},L"StopUnc"));page_actions_.Children().Append(row);children.Append(label(L"\\\\sfs$\\path\\image.squashfs\n\\\\sfs$\\UNC\\server\\share\\image.dwarfs\n\\\\sfs.localhost\\C\\image.erofs"));}
void MainWindow::device_page(){
    auto children=body_.Children();children.Append(label(tr(L"Connected devices",L"设备管理"),24));
    try{settings_=Settings::load();}catch(...){report(std::current_exception());}
    children.Append(label(tr(L"Browse portable devices and Android files through UNC paths. ADB uses the existing server; Root access requires authorization on the device.",L"通过 UNC 路径浏览便携设备及 Android 文件。ADB 连接已有服务，Root 访问需要在设备上授权。")));
    auto mtp=identify(check(tr(L"Enable MTP / PTP",L"启用 MTP / PTP"),settings_.enable_mtp),L"DeviceMtp");
    auto adb=identify(check(tr(L"Enable ADB",L"启用 ADB"),settings_.enable_adb),L"DeviceAdb");
    auto root=identify(check(tr(L"Enable ADB Root (su)",L"启用 ADB Root（su）"),settings_.enable_adb_root),L"DeviceAdbRoot");
    children.Append(mtp);children.Append(adb);children.Append(root);
    auto port=identify(numeric(tr(L"Local ADB Server port",L"本地 ADB Server 端口"),1,65535,settings_.adb_port),L"AdbPort");children.Append(port);
    auto notification=identify(check(tr(L"Show progress notifications for slow archive opens",L"镜像打开耗时较长时显示进度通知"),settings_.show_open_progress),L"OpenProgress");children.Append(notification);
    auto list=identify(ListView(),L"DeviceList");list.Height(180);children.Append(list);
    auto paths=std::make_shared<std::vector<std::u16string>>();
    auto device_status=identify(label(tr(L"Refreshing devices",L"正在刷新设备")),L"DeviceStatus");children.Append(device_status);
    Button refresh_button;refresh_button.Content(box_value(tr(L"Refresh",L"刷新")));identify(refresh_button,L"RefreshDevices");
    auto refresh=[this,list,paths,port,mtp,adb,root,device_status,weak=make_weak(refresh_button)]{
        try{
            auto settings=settings_;settings.adb_port=number(port,65535);
            if(!settings.adb_port)throw std::invalid_argument("invalid ADB Server port");
            settings.enable_mtp=checked(mtp);settings.enable_adb=checked(adb);settings.enable_adb_root=checked(root);
            if(auto button=weak.get())refresh_devices(std::move(settings),list,paths,device_status,button);
        }catch(...){report(std::current_exception());}
    };
    refresh_button.Click([refresh](auto const&,auto const&){refresh();});
    auto root_buttons=panel(true);
    for(auto const& kind:{std::u16string(u"mtp"),std::u16string(u"adb"),std::u16string(u"adb.r")}){
        auto path=u"\\\\sfs$\\"+kind;
        root_buttons.Children().Append(button(text(kind),[this,path]{
            run([path](std::stop_token token){start_agent(token);open_in_explorer(path);return std::function<void()>{};},tr(L"Opening device namespace",L"正在打开设备目录"));
        },kind==u"mtp"?L"OpenMtp":kind==u"adb"?L"OpenAdb":L"OpenAdbRoot"));
    }
    children.Append(root_buttons);
    page_actions_.Children().Append(refresh_button);
    page_actions_.Children().Append(button(tr(L"Open selected",L"打开选中设备"),[this,list,paths]{
        auto i=list.SelectedIndex();if(i<0||static_cast<std::size_t>(i)>=paths->size()||(*paths)[i].empty())return;auto path=(*paths)[i];
        run([path](std::stop_token token){start_agent(token);open_in_explorer(path);return std::function<void()>{};},tr(L"Opening device",L"正在打开设备"));
    },L"OpenDevice"));
    auto save=button(tr(L"Save and apply",L"保存并应用"),[this,mtp,adb,root,port,notification]{
        try{auto settings=Settings::load();settings.enable_mtp=checked(mtp);settings.enable_adb=checked(adb);settings.enable_adb_root=checked(root);settings.adb_port=number(port,65535);settings.show_open_progress=checked(notification);
            run([this,settings](std::stop_token token){auto running=agent_running();settings.save();if(running){stop_agent(token);start_agent(token);}return [this,settings]{settings_=settings;};},tr(L"Applying device settings",L"正在应用设备设置"));
        }catch(...){report(std::current_exception());}
    },L"ApplyDevices");accent(save);page_actions_.Children().Append(save);
    refresh();
}
fire_and_forget MainWindow::refresh_devices(Settings settings,ListView list,std::shared_ptr<std::vector<std::u16string>> paths,TextBlock state,Button refresh){
    auto lifetime=get_strong();
    if(closing_)co_return;
    device_stop_.request_stop();device_stop_=std::stop_source();
    auto token=device_stop_.get_token();auto revision=preview_revision_;auto chinese=chinese_;
    refresh.IsEnabled(false);list.Items().Clear();paths->clear();state.Text(tr(L"Enumerating devices",L"正在枚举设备"));
    apartment_context ui;
    using Row=std::pair<std::u16string,std::u16string>;
    std::vector<Row> rows;
    std::exception_ptr error;
    co_await resume_background();
    try{
        auto query=[&](std::u16string kind){
            std::vector<Row> result;
            if(token.stop_requested())return result;
            try{
                auto provider=make_device_provider(kind,settings);
                std::stop_callback cancel(token,[&]{provider->cancel();});
                auto devices=list_connected_devices(provider);
                if(devices.empty())result.emplace_back(kind+u": "+(chinese?u"没有连接的设备":u"No connected devices"),u"");
                for(auto& d:devices){
                    auto path=u"\\\\sfs$\\"+kind+u"\\"+d.component;
                    result.emplace_back(path+u"  ·  "+to_utf16(d.device.state),path);
                }
            }catch(const std::exception& e){
                try{result.emplace_back(kind+u": "+to_utf16(e.what()),u"");}
                catch(...){result.emplace_back(kind+(chinese?u": 无法枚举设备":u": Cannot enumerate devices"),u"");}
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
    for(auto const& row:rows){list.Items().Append(box_value(text(row.first)));paths->push_back(row.second);}
    state.Text(tr(L"Device list updated",L"设备列表已更新"));
}
void MainWindow::remote_page(){
    auto children=body_.Children();children.Append(label(tr(L"Remote connections",L"远程连接"),24));
    children.Append(label(tr(L"Saved connections appear under the corresponding protocol in \\\\$sfs\\. Credentials are protected for this Windows user.",L"已保存的连接显示在 \\\\$sfs\\ 中对应的协议目录下。凭据由当前 Windows 用户的加密机制保护。")));
    auto profiles=std::make_shared<std::vector<RemoteConnection>>(load_remote_connections());
    auto list=identify(ListView(),L"RemoteConnections");list.Height(140);children.Append(list);
    auto refresh=[profiles,list]{list.Items().Clear();for(auto& p:*profiles)list.Items().Append(box_value(text(std::string(remote_protocol_name(p.protocol))+"   "+p.name+"   "+p.endpoint)));};refresh();
    auto name=identify(box(tr(L"Connection name",L"连接名称")),L"RemoteName");
    auto protocol=identify(combo(tr(L"Protocol",L"协议"),{L"dav",L"s3",L"ftp",L"ftps",L"sftp",L"scp"},0),L"RemoteProtocol");
    auto endpoint=identify(box(tr(L"Endpoint / SSH host[:port]",L"服务器地址 / SSH 主机[:端口]")),L"RemoteEndpoint");
    auto root=identify(box(tr(L"Remote directory or prefix",L"远程目录或对象前缀"),L"/"),L"RemoteRoot");
    auto user=identify(box(tr(L"Username / S3 access key",L"用户名 / S3 Access Key")),L"RemoteUser");
    PasswordBox secret;secret.Header(box_value(tr(L"Password / secret key / key passphrase",L"密码 / Secret Key / 私钥口令")));identify(secret,L"RemoteSecret");
    PasswordBox session;session.Header(box_value(tr(L"S3 session token (optional)",L"S3 会话令牌（可选）")));identify(session,L"RemoteSessionToken");
    auto bucket=identify(box(tr(L"S3 bucket",L"S3 存储桶")),L"RemoteBucket");
    auto region=identify(box(tr(L"S3 region",L"S3 区域"),L"us-east-1"),L"RemoteRegion");
    auto fingerprint=identify(box(tr(L"SSH host fingerprint (SHA256:...)",L"SSH 主机指纹（SHA256:...）")),L"RemoteHostKey");
    auto key=identify(box(tr(L"SSH private key file (optional)",L"SSH 私钥文件（可选）")),L"RemotePrivateKey");
    auto shell_root=identify(box(tr(L"SSH command root mapping (optional)",L"SSH 命令根目录映射（可选）")),L"RemoteShellRoot");
    auto ssh=identify(check(tr(L"Use SSH helper for server-side file operations",L"使用 SSH 辅助执行服务器本机文件操作"),true),L"RemoteSshHelper");
    auto sudo=identify(check(tr(L"SCP: use non-interactive sudo (requires server authorization)",L"SCP：使用非交互式 sudo（需要服务器授权）"),false),L"RemoteSudo");
    auto ca=identify(box(tr(L"TLS CA certificate file (optional)",L"TLS CA 证书文件（可选）")),L"RemoteCaFile");
    auto partial=identify(check(tr(L"WebDAV: explicitly enable server-specific partial PUT",L"WebDAV：显式启用服务器特有的部分 PUT"),false),L"RemotePartialPut");
    auto implicit_tls=identify(check(tr(L"FTPS: implicit TLS",L"FTPS：隐式 TLS"),false),L"RemoteImplicitTls");
    auto readonly=identify(check(tr(L"Read-only connection",L"只读连接"),false),L"RemoteReadOnly");
    auto mode=identify(combo(tr(L"Write cache policy",L"写入缓存策略"),{tr(L"Automatic",L"自动"),tr(L"Write back",L"写回"),tr(L"Direct",L"直接")},0),L"RemoteCacheMode");
    auto cache=identify(numeric(tr(L"Write cache limit (MiB)",L"写入缓存容量上限（MiB）"),0,32768,512),L"RemoteCacheMiB");
    auto read_cache=identify(numeric(tr(L"Read cache limit (MiB; 0 disables)",L"读取缓存容量上限（MiB，0 表示禁用）"),0,1024,32),L"RemoteReadCacheMiB");
    auto ttl=identify(numeric(tr(L"Metadata cache lifetime (seconds; 0 disables)",L"元数据缓存有效期（秒，0 表示禁用）"),0,3600,5),L"RemoteMetadataSeconds");
    auto timeout=identify(numeric(tr(L"Request timeout (seconds)",L"请求超时（秒）"),1,3600,60),L"RemoteTimeoutSeconds");
    auto editing=std::make_shared<int>(-1);
    auto load=[=](const RemoteConnection& p){
        name.Text(text(p.name));protocol.SelectedIndex(static_cast<int>(p.protocol));endpoint.Text(text(p.endpoint));root.Text(text(p.root));user.Text(text(p.username));secret.Password(text(p.secret));session.Password(text(p.session_token));bucket.Text(text(p.bucket));region.Text(text(p.region));fingerprint.Text(text(p.host_key));key.Text(text(p.private_key));shell_root.Text(text(p.shell_root));ca.Text(text(p.ca_file));ssh.IsChecked(p.ssh_helper);sudo.IsChecked(p.sudo);partial.IsChecked(p.partial_put);implicit_tls.IsChecked(p.implicit_tls);readonly.IsChecked(p.read_only);mode.SelectedIndex(p.cache_mode=="writeback"?1:p.cache_mode=="direct"?2:0);cache.Value(p.cache_mib);read_cache.Value(p.read_cache_mib);ttl.Value(p.metadata_seconds);timeout.Value(p.timeout_seconds);
    };
    auto read=[=]{
        RemoteConnection p;p.name=to_utf8(u16(name.Text()));p.protocol=parse_remote_protocol(selected_text(protocol));p.endpoint=to_utf8(u16(endpoint.Text()));p.root=to_utf8(u16(root.Text()));p.username=to_utf8(u16(user.Text()));p.secret=to_utf8(u16(secret.Password()));p.session_token=to_utf8(u16(session.Password()));p.bucket=to_utf8(u16(bucket.Text()));p.region=to_utf8(u16(region.Text()));p.host_key=to_utf8(u16(fingerprint.Text()));p.private_key=to_utf8(u16(key.Text()));p.shell_root=to_utf8(u16(shell_root.Text()));p.ca_file=to_utf8(u16(ca.Text()));p.ssh_helper=checked(ssh);p.sudo=p.protocol==RemoteProtocol::scp&&checked(sudo);p.partial_put=p.protocol==RemoteProtocol::dav&&checked(partial);p.implicit_tls=p.protocol==RemoteProtocol::ftps&&checked(implicit_tls);p.read_only=checked(readonly);p.cache_mode=mode.SelectedIndex()==1?"writeback":mode.SelectedIndex()==2?"direct":"auto";p.cache_mib=number(cache,32768);p.read_cache_mib=number(read_cache,1024);p.metadata_seconds=number(ttl,3600);p.timeout_seconds=number(timeout,3600);return p;
    };
    auto specific=panel();
    specific.Children().Append(bucket);specific.Children().Append(region);specific.Children().Append(session);
    auto ssh_fields=panel();ssh_fields.Children().Append(fingerprint);ssh_fields.Children().Append(key);ssh_fields.Children().Append(shell_root);ssh_fields.Children().Append(ssh);ssh_fields.Children().Append(sudo);
    ssh_fields.Children().Append(button(tr(L"Read host fingerprint",L"读取主机指纹"),[this,read,fingerprint]{try{auto p=read();run([p,fingerprint,this](std::stop_token){auto value=probe_ssh_host_key(p);return [this,fingerprint,value]{fingerprint.Text(text(value));status_.Text(tr(L"Compare this fingerprint with a trusted server record before saving.",L"保存前，请与可信的服务器主机指纹记录核对。"));};},tr(L"Reading SSH host key",L"正在读取 SSH 主机密钥"));}catch(...){report(std::current_exception());}},L"RemoteProbeKey"));
    auto s3_note=label(tr(L"S3 stores complete objects. Automatic and Write back use the configured local cache for random writes. Empty directories are represented by zero-byte directory objects.",L"S3 按完整对象存储数据。自动和写回模式使用本地缓存完成随机写入，空目录通过零字节对象表示。"));
    auto show_fields=[=]{
        auto i=protocol.SelectedIndex();s3_note.Visibility(i==1?Visibility::Visible:Visibility::Collapsed);specific.Visibility(i==1?Visibility::Visible:Visibility::Collapsed);ssh_fields.Visibility(i>=4?Visibility::Visible:Visibility::Collapsed);sudo.Visibility(i==5?Visibility::Visible:Visibility::Collapsed);ca.Visibility(i==0||i==1||i==3?Visibility::Visible:Visibility::Collapsed);partial.Visibility(i==0?Visibility::Visible:Visibility::Collapsed);implicit_tls.Visibility(i==3?Visibility::Visible:Visibility::Collapsed);
    };
    protocol.SelectionChanged([show_fields](auto const&,auto const&){show_fields();});show_fields();
    list.SelectionChanged([=](auto const&,auto const&){auto i=list.SelectedIndex();if(i>=0&&static_cast<std::size_t>(i)<profiles->size()){*editing=i;load(profiles->at(i));}});
    auto actions=panel(true);
    actions.Children().Append(button(tr(L"New",L"新建"),[=]{*editing=-1;list.SelectedIndex(-1);load(RemoteConnection{});},L"RemoteNew"));
    actions.Children().Append(button(tr(L"Test connection",L"测试连接"),[this,read]{try{auto p=read();validate_remote_connection(p);run([p](std::stop_token){auto transport=make_remote_transport(p);(void)transport->list("/");return std::function<void()>{};},tr(L"Testing remote connection",L"正在测试远程连接"));}catch(...){report(std::current_exception());}},L"RemoteTest"));
    actions.Children().Append(button(tr(L"Open",L"打开"),[=,this]{try{auto i=list.SelectedIndex();if(i<0)throw std::invalid_argument("Select a saved connection");auto p=profiles->at(i);run([p](std::stop_token stop){start_agent(stop);open_in_explorer(u"\\\\$sfs\\"+to_utf16(std::string(remote_protocol_name(p.protocol)))+u"\\"+to_utf16(p.name));return std::function<void()>{};},tr(L"Opening connection",L"正在打开远程连接"));}catch(...){report(std::current_exception());}},L"RemoteOpen"));
    children.Append(actions);children.Append(name);children.Append(protocol);children.Append(endpoint);children.Append(root);children.Append(user);children.Append(secret);children.Append(specific);children.Append(ssh_fields);children.Append(ca);children.Append(partial);children.Append(implicit_tls);children.Append(readonly);children.Append(label(tr(L"Connection cache settings",L"当前连接的缓存设置"),18));children.Append(mode);children.Append(cache);children.Append(read_cache);children.Append(ttl);children.Append(timeout);children.Append(s3_note);
    auto update_cache_controls=[=]{cache.IsEnabled(mode.SelectedIndex()!=2&&!checked(readonly));mode.IsEnabled(!checked(readonly));};
    mode.SelectionChanged([update_cache_controls](auto const&,auto const&){update_cache_controls();});
    readonly.Checked([update_cache_controls](auto const&,auto const&){update_cache_controls();});
    readonly.Unchecked([update_cache_controls](auto const&,auto const&){update_cache_controls();});
    update_cache_controls();
    children.Append(label(tr(L"Automatic: use native random writes when available. Writeback: stage changes locally and upload on flush. Direct: reject operations requiring a write cache.",L"自动：优先直接随机写入。写回：先保存到本地缓存，在刷新时上传。直接：拒绝需要写入缓存的操作。")));
    auto copy_from=identify(box(tr(L"Server-side copy: source path",L"服务器本机复制：源路径")),L"RemoteCopySource");
    auto copy_to=identify(box(tr(L"Server-side copy: destination path",L"服务器本机复制：目标路径")),L"RemoteCopyTarget");
    children.Append(copy_from);children.Append(copy_to);
    children.Append(button(tr(L"Copy on server",L"在服务器上复制"),[=,this]{
        try{auto i=list.SelectedIndex();if(i<0)throw std::invalid_argument("Select a saved connection");
            auto p=profiles->at(i);auto from=to_utf8(u16(copy_from.Text())),to=to_utf8(u16(copy_to.Text()));
            run([p,from,to](std::stop_token){copy_remote_file(remote_protocol_name(p.protocol),p.name,from,to);return std::function<void()>{};},tr(L"Copying on remote server",L"正在服务器上复制文件"));
        }catch(...){report(std::current_exception());}
    },L"RemoteServerCopy"));
    children.Append(button(tr(L"Open namespace root",L"打开统一根目录"),[this]{
        run([](std::stop_token stop){start_agent(stop);open_in_explorer(u"\\\\$sfs\\root");return std::function<void()>{};},tr(L"Opening namespace",L"正在打开统一目录"));
    },L"RemoteOpenRoot"));
    auto retry_path=identify(box(tr(L"Pending file path (within connection)",L"待上传文件路径（连接内）")),L"RemoteRetryPath");
    children.Append(retry_path);
    children.Append(button(tr(L"Retry pending upload",L"重试待上传文件"),[=,this]{
        try{auto i=list.SelectedIndex();if(i<0)throw std::invalid_argument("Select a saved connection");
            auto p=profiles->at(i);auto path=to_utf8(u16(retry_path.Text()));
            run([p,path](std::stop_token){recover_remote_file(remote_protocol_name(p.protocol),p.name,path);return std::function<void()>{};},tr(L"Recovering pending upload",L"正在恢复待上传文件"));
        }catch(...){report(std::current_exception());}
    },L"RemoteRetry"));
    children.Append(button(tr(L"Open pending write cache",L"打开待上传写入缓存"),[this]{try{auto dir=settings_directory()/L"remote-cache";fs::create_directories(dir);open_in_explorer(dir.u16string());}catch(...){report(std::current_exception());}},L"RemoteRecovery"));
    auto save=[=,this](std::vector<RemoteConnection> values){run([this,values=std::move(values)](std::stop_token stop){save_remote_connections(values);if(agent_running()){stop_agent(stop);start_agent(stop);}return [this]{navigate(6);};},tr(L"Saving remote connections",L"正在保存远程连接"));};
    page_actions_.Children().Append(button(tr(L"Save and apply",L"保存并应用"),[=,this]{try{auto p=read();validate_remote_connection(p);auto values=*profiles;if(*editing>=0)values.at(*editing)=std::move(p);else values.push_back(std::move(p));save(std::move(values));}catch(...){report(std::current_exception());}},L"RemoteSave"));
    page_actions_.Children().Append(button(tr(L"Remove connection",L"删除连接"),[=,this]{try{auto i=list.SelectedIndex();if(i<0)throw std::invalid_argument("Select a saved connection");auto values=*profiles;values.erase(values.begin()+i);save(std::move(values));}catch(...){report(std::current_exception());}},L"RemoteRemove"));
}
void MainWindow::about_page(){body_.Children().Append(label(L"WinArchiveFSPro",28));body_.Children().Append(label(tr(L"Appearance",L"外观"),18));auto current_theme=identify(label(L""),L"CurrentTheme");auto theme_label=[this,current_theme](std::string_view value){current_theme.Text(value=="dark"?tr(L"Current appearance: Dark",L"当前外观：深色"):value=="light"?tr(L"Current appearance: Light",L"当前外观：浅色"):tr(L"Current appearance: System",L"当前外观：跟随系统"));};theme_label(settings_.theme);body_.Children().Append(current_theme);auto themes=panel(true);auto set_theme=[this,theme_label](std::string value){try{auto s=Settings::load();s.theme=std::move(value);s.save();settings_=s;LayoutRoot().RequestedTheme(s.theme=="dark"?ElementTheme::Dark:s.theme=="light"?ElementTheme::Light:ElementTheme::Default);theme_label(s.theme);}catch(...){report(std::current_exception());}};themes.Children().Append(button(tr(L"System",L"跟随系统"),[set_theme]{set_theme("system");},L"ThemeSystem"));themes.Children().Append(button(tr(L"Light",L"浅色"),[set_theme]{set_theme("light");},L"ThemeLight"));themes.Children().Append(button(tr(L"Dark",L"深色"),[set_theme]{set_theme("dark");},L"ThemeDark"));body_.Children().Append(themes);
    body_.Children().Append(label(tr(L"File Explorer integration",L"资源管理器集成"),18));
    body_.Children().Append(label(tr(L"Add or remove the Mount command for supported archives. Signed Explorer packages enable the Windows 11 modern menu; otherwise use Show more options.",L"注册或删除受支持存档的挂载菜单。Windows 11 中，已签名的扩展包可启用新版右键菜单；其他情况可通过显示更多选项访问。")));
    auto menu_state=identify(label(L""),L"MountMenuStatus");
    body_.Children().Append(menu_state);
    auto menu_actions=panel(true);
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
    menu_actions.Children().Append(register_menu);menu_actions.Children().Append(remove_menu);
    body_.Children().Append(menu_actions);body_.Children().Append(label(tr(L"Read-only archive filesystem manager\nSquashFS · DwarFS · EROFS\nC++23 · WinUI 3 · WinFsp",L"只读存档文件系统管理器\nSquashFS · DwarFS · EROFS\nC++23 · WinUI 3 · WinFsp")));body_.Children().Append(button(tr(L"Check WinFsp runtime",L"检查 WinFsp 运行时"),[this]{try{status_.Text(text(winfsp_runtime_info()));}catch(...){report(std::current_exception());}}));body_.Children().Append(button(tr(L"Open tools folder",L"打开工具目录"),[this]{try{open_in_explorer((application_directory()/L"tools").u16string());}catch(...){report(std::current_exception());}}));}
void MainWindow::apply_command_line(){try{int count=0;auto raw=CommandLineToArgvW(GetCommandLineW(),&count);if(!raw)return;struct Guard{LPWSTR* p;~Guard(){LocalFree(p);}}guard{raw};std::vector<fs::path> args;for(int i=1;i<count;++i)args.emplace_back(raw[i]);if(args.empty())return;if((args[0]==L"--pack-list"||args[0]==L"--server-paste-list")&&args.size()==2){auto list=fs::absolute(args[1]);if(fs::file_size(list)>16u<<20)throw std::runtime_error("selection list too large");std::ifstream in(list,std::ios::binary);if(!in)throw std::runtime_error("cannot read selection list");std::vector<char> bytes((std::istreambuf_iterator<char>(in)),{});if(bytes.size()%2||bytes.size()>16u<<20)throw std::runtime_error("invalid selection list");std::u16string name;for(size_t i=0;i<bytes.size();i+=2){auto ch=static_cast<char16_t>(static_cast<unsigned char>(bytes[i])|(static_cast<unsigned>(static_cast<unsigned char>(bytes[i+1]))<<8));if(ch)name+=ch;else if(!name.empty()){sources_.emplace_back(name);name.clear();}}if(!name.empty())throw std::runtime_error("invalid selection list");in.close();if(fs::equivalent(list.parent_path(),fs::temp_directory_path())&&list.filename().wstring().starts_with(L"wsq")){std::error_code ec;fs::remove(list,ec);}if(args[0]==L"--server-paste-list"){if(sources_.size()<2)throw std::invalid_argument("Invalid server paste selection");auto paths=std::move(sources_);sources_.clear();auto target=paths.front();paths.erase(paths.begin());run([this,target,paths=std::move(paths)](std::stop_token stop){paste_remote_files(target,paths,stop);return [this]{Close();};},tr(L"Copying on remote server",L"正在服务器上复制文件"));}else navigate(1);}else if(args[0]==L"--pack"&&args.size()>1){sources_.assign(args.begin()+1,args.end());navigate(1);}else if(args[0]==L"--unc"&&args.size()==2){open_image(args[1],3);}else if(args[0]==L"--eject"&&args.size()==2){auto d=args[1].u16string();run([this,d](std::stop_token){eject_volume(d);return [this]{Close();};},tr(L"Ejecting",L"正在弹出"));}else if(args.size()==1)open_image(args[0]);else if(args.size()==2&&(args[0]==L"--open"||args[0]==L"--mount"||args[0]==L"--extract"))open_image(args[1],args[0]==L"--mount"?1:args[0]==L"--extract"?2:0);else throw std::invalid_argument("invalid command line");}catch(...){report(std::current_exception());}}
}
