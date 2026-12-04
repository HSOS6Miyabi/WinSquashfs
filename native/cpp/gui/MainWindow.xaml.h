// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "pch.h"
#include "MainWindow.g.h"
namespace winrt::WinArchiveFSPro::implementation {
struct MainWindow:MainWindowT<MainWindow> {
    MainWindow();
    void apply_command_line();
private:
    using Task=std::function<std::function<void()>(std::stop_token)>;
    using Node=archivefs::ArchiveTree::NodePtr;
    bool chinese_=false,busy_=false,closing_=false,source_check_pending_=false;
    int page_=-1,remote_selection_=-1;
    bool remote_confirmation_open_=false;
    std::function<bool()> remote_dirty_;
    std::function<void()> pack_sources_changed_,browser_resize_;
    std::uint64_t preview_revision_=0;
    std::stop_source preview_stop_,device_stop_;
    std::stop_source stop_;
    std::function<void()> cancel_password_dialog_;
    std::shared_ptr<archivefs::ArchiveTree> archive_;
    Node directory_;
    std::filesystem::path image_;
    std::vector<Node> visible_;
    std::vector<std::filesystem::path> sources_;
    std::vector<std::shared_ptr<archivefs::MountedVolume>> mounts_;
    archivefs::Settings settings_;
    Microsoft::UI::Xaml::Controls::StackPanel body_{nullptr},page_actions_{nullptr};
    Microsoft::UI::Xaml::Controls::NavigationView nav_host_{nullptr};
    std::array<Microsoft::UI::Xaml::Controls::NavigationViewItem,7> nav_items_{{nullptr,nullptr,nullptr,nullptr,nullptr,nullptr,nullptr}};
    Microsoft::UI::Xaml::Controls::ScrollViewer scroll_{nullptr};
    Microsoft::UI::Xaml::Controls::ContentControl page_actions_host_{nullptr};
    Microsoft::UI::Dispatching::DispatcherQueueTimer mount_timer_{nullptr};
    Microsoft::UI::Xaml::Controls::TextBlock status_{nullptr};
    Microsoft::UI::Xaml::Controls::ProgressRing progress_{nullptr};
    Microsoft::UI::Xaml::Controls::Button cancel_{nullptr},mount_button_{nullptr},
        close_button_{nullptr},up_button_{nullptr},verify_button_{nullptr},
        extract_selected_button_{nullptr},extract_all_button_{nullptr},
        open_unc_button_{nullptr},copy_unc_button_{nullptr},mount_open_button_{nullptr},mount_eject_button_{nullptr},search_button_{nullptr};
    Microsoft::UI::Xaml::Controls::Button source_remove_button_{nullptr},source_clear_button_{nullptr};
    Microsoft::UI::Xaml::Controls::ComboBox drive_choice_{nullptr};
    Microsoft::UI::Xaml::Controls::TextBlock image_summary_{nullptr},mount_empty_{nullptr};
    Microsoft::UI::Xaml::Controls::ListView entries_{nullptr},source_list_{nullptr},mount_list_{nullptr};
    Microsoft::UI::Xaml::Controls::TextBox address_{nullptr},filter_{nullptr},preview_{nullptr};
    hstring tr(std::wstring_view en,std::wstring_view zh)const{return hstring(chinese_?zh:en);}
    HWND hwnd();
    fire_and_forget run(Task task,hstring message,std::function<void(std::exception_ptr)> on_error={},bool cancellable=true);
    void report(std::exception_ptr error);
    void navigate(int page);
    void browser();void creator();void mount_page();void unc_page();void about_page();void device_page();void remote_page();
    void remote_editor(std::vector<archivefs::RemoteConnection> profiles,int index);
    void apply_remote_profiles(std::vector<archivefs::RemoteConnection> expected,std::vector<archivefs::RemoteConnection> replacement,int selection);
    void finish_remote_confirmation() noexcept;
    fire_and_forget confirm_remote_leave(int page);
    fire_and_forget confirm_remote_remove(std::vector<archivefs::RemoteConnection> profiles,int index);
    fire_and_forget refresh_devices(archivefs::Settings settings,Microsoft::UI::Xaml::Controls::ListView list,
        std::shared_ptr<std::vector<std::u16string>> paths,Microsoft::UI::Xaml::Controls::TextBlock state,Microsoft::UI::Xaml::Controls::Button refresh);
    void open_image(std::filesystem::path path,int mode=0,std::u16string drive={});
    fire_and_forget unlock_archive_path(std::filesystem::path path,int mode,std::u16string drive,bool rejected,std::filesystem::path resume_path={},std::function<void()> on_unlocked={});
    void unlock_archive();
    struct BatchExtraction {
        std::vector<std::filesystem::path> sources;
        std::filesystem::path destination;
        std::vector<std::filesystem::path> outputs;
        std::size_t next=0;
    };
    void extract_batch_gui(std::shared_ptr<BatchExtraction> batch);
    void open_error(std::filesystem::path path,int mode,std::u16string drive,std::exception_ptr error);
    void refresh_entries();
    void search_subtree();fire_and_forget preview_selected();void extract(bool all);void mount_image();
    void mount_path(std::filesystem::path path,std::u16string drive);
    void refresh_drive_choices();
    void update_browser_buttons();
    fire_and_forget check_source();
    fire_and_forget accept_drop(Microsoft::UI::Xaml::DragEventArgs args,bool create);
    void refresh_sources();void refresh_mounts();
    std::vector<std::filesystem::path> pick(bool folder,bool multi=false,bool save=false,bool archives=false);
};
}
namespace winrt::WinArchiveFSPro::factory_implementation {struct MainWindow:MainWindowT<MainWindow,implementation::MainWindow>{};}
