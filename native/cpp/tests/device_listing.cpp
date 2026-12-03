// SPDX-License-Identifier: GPL-3.0-only
#include "projection.hpp"
#include "decoder_backend.hpp"
#include <array>
#include <atomic>
#include <barrier>
#include <charconv>
#include <future>
#include <iostream>
#include <semaphore>

using namespace archivefs;
using namespace std::chrono_literals;
namespace {
void check(bool value,const char* message){if(!value)throw std::runtime_error(message);}
class ListingDevice final:public DeviceProvider {
public:
    static constexpr unsigned count=2000;
    std::atomic<unsigned> enumerations{0},listings{0},stats{0},reads{0},revision{1},folder_modified{1},folder_revision{1};
    std::atomic<bool> connected{true},another_device{false},extra{false},removed{false},renamed{false},folder_removed{false},block{false},block_stat{false};
    std::binary_semaphore entered{0},release{0};
    static std::string id(unsigned i){return "/storage/photos/"+std::to_string(i);}
    static std::string filename(unsigned i){return "file-"+std::to_string(i)+(i%200==0?".zip":".bin");}
    RemoteObject object(unsigned i)const{
        auto name=i==1&&renamed.load()?"renamed.bin":filename(i);
        const auto version=i==1?revision.load():1;
        return {id(i),std::move(name),false,16,version,std::to_string(version)};
    }
    std::vector<RemoteDevice> devices()override{
        ++enumerations;
        if(!connected)return {};
        std::vector<RemoteDevice> result{{"serial","phone","device"}};
        if(another_device)result.push_back({"second","another-phone","device"});
        return result;
    }
    std::string root_id()const override{return "/";}
    std::vector<RemoteObject> children(std::string_view,std::string_view parent)override{
        ++listings;std::this_thread::sleep_for(5ms);
        if(!connected)throw DeviceFailure(DeviceError::offline,"Device disconnected");
        if(parent=="/")return {{"/storage","storage",true,0,0,"storage"}};
        if(parent=="/storage")return folder_removed?std::vector<RemoteObject>{}:std::vector<RemoteObject>{{"/storage/photos","photos",true,0,folder_modified.load(),std::to_string(folder_revision.load())}};
        if(parent!="/storage/photos"||folder_removed)throw DeviceFailure(DeviceError::missing,"Missing directory");
        std::vector<RemoteObject> result;result.reserve(count+1);
        for(unsigned i=0;i<count;++i)if(i!=1||!removed)result.push_back(object(i));
        if(extra)result.push_back({"/storage/photos/new","new.bin",false,16,1,"new"});
        if(block.exchange(false)){entered.release();release.acquire();}
        return result;
    }
    RemoteObject stat(std::string_view,std::string_view path)override{
        ++stats;std::this_thread::sleep_for(2ms);
        if(!connected)throw DeviceFailure(DeviceError::offline,"Device disconnected");
        unsigned i=0;auto leaf=path.substr(path.rfind('/')+1);
        auto parsed=std::from_chars(leaf.data(),leaf.data()+leaf.size(),i);
        if(parsed.ec!=std::errc{}||parsed.ptr!=leaf.data()+leaf.size()||i>=count||(i==1&&removed))
            throw DeviceFailure(DeviceError::missing,"Missing file");
        auto result=object(i);
        if(block_stat.exchange(false)){entered.release();release.acquire();}
        return result;
    }
    void read_exact(std::string_view,std::string_view path,std::uint64_t offset,std::span<std::byte> bytes)override{
        ++reads;check(offset<=16&&bytes.size()<=16-offset,"Device read bounds");
        auto value=path==id(1)?revision.load():1;
        std::fill(bytes.begin(),bytes.end(),std::byte(value));
    }
};
std::u16string file_path(unsigned i){return u"\\adb\\phone\\storage\\photos\\"+to_utf16(ListingDevice::filename(i));}
bool rejected(const std::function<void()>& operation){try{operation();return false;}catch(DeviceFailure const&){return true;}}
}
int main(){try{
    unsigned decoded=0;
    ArchiveSourceOpener decode=[&](std::shared_ptr<const RandomAccessSource> source)->std::shared_ptr<ArchiveTree>{
        ++decoded;std::array<std::byte,1> byte{};source->read_exact(0,byte);throw UnknownArchiveFormat{};
    };
    auto pool=std::make_shared<ImagePool>([](auto const&,SourcePolicy)->std::shared_ptr<ArchiveTree>{throw UnknownArchiveFormat{};},ImagePool::Settings{},decode);
    auto provider=std::make_shared<ListingDevice>();
    auto devices=device_projection(provider,pool,u"adb");
    auto projection=namespace_projection();projection->replace_routes({{u"adb",devices}});
    auto directory=projection->open(u"\\adb\\phone\\storage\\photos");
    auto listed=projection->list(directory);
    check(listed.size()==ListingDevice::count&&provider->listings==3,"Large directory metadata");
    auto started=std::chrono::steady_clock::now();
    std::vector<ProjectedNodePtr> handles;handles.reserve(ListingDevice::count);
    for(unsigned i=0;i<ListingDevice::count;++i){
        auto node=projection->open_metadata(file_path(i));
        check(node&&projection->query_info(node).directory==(i%200==0),"Listed file attributes");
        handles.push_back(std::move(node));
    }
    auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
    check(provider->stats==0&&provider->reads==0&&decoded==0,"Metadata lookup does not stat or decode files");
    check(provider->enumerations==1&&provider->listings==3,"Metadata lookup reuses ancestor directories");
    std::cout<<"METRIC device metadata entries="<<handles.size()<<" elapsed_ms="<<elapsed<<" stat=0 read=0 decode=0\n";
    std::this_thread::sleep_for(1100ms);
    for(unsigned i=0;i<ListingDevice::count;++i)check(projection->query_info(projection->open_metadata(file_path(i))).directory==(i%200==0),"Repeated metadata lookup");
    check(provider->enumerations==1&&provider->listings==3&&provider->stats==0,"Lookup retains directory snapshots beyond one second");
    provider->revision=2;
    auto refreshed=projection->list(directory);
    check(refreshed.size()==ListingDevice::count&&provider->listings==4,"Explicit directory refresh");
    check(rejected([&]{projection->query_info(handles[1]);}),"Refresh invalidates a held source after LRU eviction");
    check(!rejected([&]{projection->query_info(handles[2]);}),"Refresh retains unchanged nodes");
    auto file=projection->open(file_path(1));std::array<std::byte,1> byte{};
    check(projection->read(file,0,byte)==1&&byte[0]==std::byte{2}&&provider->stats==1,"Content read validates current identity");
    provider->revision=3;
    std::this_thread::sleep_for(1100ms);
    check(rejected([&]{projection->read(file,0,byte);}),"Content change retires the previous source");
    auto replaced=projection->open(file_path(1));
    check(projection->read(replaced,0,byte)==1&&byte[0]==std::byte{3},"Content identity failure refreshes directory metadata");
    auto raw=projection->open(file_path(0));
    check(raw&&!raw->info.directory&&decoded==1&&projection->read(raw,0,byte)==1,"Unknown archive extension retains raw file access");
    provider->extra=true;provider->renamed=true;
    std::this_thread::sleep_for(1100ms);
    auto added=projection->open_metadata(u"\\adb\\phone\\storage\\photos\\new.bin");
    check(added&&added->info.size==16,"Missing name refreshes the containing directory");
    check(!projection->open_metadata(file_path(1)),"Renamed file no longer uses the previous name");
    check(projection->open(u"\\adb\\phone\\storage\\photos\\renamed.bin")->source->filename()=="renamed.bin","Renamed source filename");
    const auto before=provider->listings.load();
    for(unsigned i=0;i<25;++i)check(!projection->open_metadata(u"\\adb\\phone\\storage\\photos\\absent.bin"),"Missing file lookup");
    check(provider->listings==before,"Missing names share the directory refresh interval");
    auto storage=projection->open(u"\\adb\\phone\\storage");
    provider->folder_modified=2;
    check(projection->list(storage).size()==1,"Parent directory metadata refresh");
    check(projection->read(raw,0,byte)==1,"Directory timestamp updates retain unchanged descendants");
    provider->folder_removed=true;std::this_thread::sleep_for(1100ms);
    check(projection->list(storage).empty(),"Removed directory is absent after refresh");
    check(rejected([&]{projection->query_info(directory);})&&rejected([&]{projection->list(directory);}),"Removed directory handles are invalid");
    check(rejected([&]{projection->read(raw,0,byte);}),"Removed parent invalidates retained descendants");
    provider->connected=false;
    check(devices->list(devices->open(u"\\")).empty(),"Device disconnect is observed");
    provider->folder_removed=false;provider->connected=true;provider->removed=true;
    std::this_thread::sleep_for(1100ms);
    check(devices->list(devices->open(u"\\")).size()==1,"Device reconnect is observed");
    auto reconnected=projection->open(u"\\adb\\phone\\storage\\photos");
    check(projection->list(reconnected).size()==ListingDevice::count,"Reconnection loads current directory contents");
    check(rejected([&]{projection->list(directory);}),"Old directory handle cannot enter a reconnected device");

    auto identity_file=projection->open(file_path(2));
    provider->folder_revision=2;std::this_thread::sleep_for(1100ms);
    auto current_storage=projection->open(u"\\adb\\phone\\storage");
    check(projection->list(current_storage).size()==1,"Replaced directory identity is observed");
    check(rejected([&]{projection->read(identity_file,0,byte);}),"Directory replacement invalidates previous descendants");
    const auto previous_listings=provider->listings.load();
    auto current_file=projection->open(file_path(2));
    check(current_file&&provider->listings==previous_listings+1,"Replaced directory receives a fresh child snapshot");
    provider->connected=false;
    check(rejected([&]{projection->read(current_file,0,byte);}),"Content access observes disconnected device");
    provider->connected=true;
    auto recovered=projection->open(file_path(2));
    check(recovered&&projection->read(recovered,0,byte)==1,"Content access reconnects without waiting for device-list expiry");
    check(rejected([&]{projection->read(current_file,0,byte);}),"A detected disconnect retires the earlier file generation");

    auto temporary=std::make_shared<ListingDevice>();auto lookups=device_projection(temporary,pool,u"adb");
    for(unsigned i=0;i<100;++i)check(lookups->query_info(lookups->open_metadata(u"\\phone\\storage\\photos")).directory,"Temporary directory metadata handle");
    check(temporary->listings==2&&temporary->enumerations==1,"Directory cache retains its node generation across short-lived handles");

    auto changing=std::make_shared<ListingDevice>();auto changes=device_projection(changing,pool,u"adb");
    auto old_file=changes->open(u"\\phone\\storage\\photos\\file-2.bin");
    changing->block_stat=true;
    auto checking=std::async(std::launch::async,[&]{std::array<std::byte,1> data{};return changes->read(old_file,0,data);});
    check(changing->entered.try_acquire_for(5s),"Identity check entered");
    std::this_thread::sleep_for(1100ms);changing->folder_revision=2;
    check(changes->list(changes->open(u"\\phone\\storage")).size()==1,"Directory replacement during identity check");
    changing->release.release();
    check(rejected([&]{checking.get();}),"Replaced source is rejected after the identity check");
    auto unaffected=changes->open(u"\\phone\\storage\\photos\\file-3.bin");
    check(changes->read(unaffected,0,byte)==1&&changing->enumerations==1,"A node replacement does not disconnect its device");

    auto concurrent=std::make_shared<ListingDevice>();auto parallel=device_projection(concurrent,pool,u"adb");
    auto parent=parallel->open(u"\\phone\\storage\\photos");
    std::barrier barrier(8);std::vector<std::future<std::size_t>> work;
    for(unsigned i=0;i<8;++i)work.push_back(std::async(std::launch::async,[&]{barrier.arrive_and_wait();return parallel->list(parent).size();}));
    for(auto& result:work)check(result.get()==ListingDevice::count,"Concurrent directory result");
    check(concurrent->listings==3,"Concurrent directory requests are coalesced");

    std::this_thread::sleep_for(1100ms);concurrent->block=true;
    auto first=std::async(std::launch::async,[&]{return parallel->list(parent);});
    check(concurrent->entered.try_acquire_for(5s),"Active device directory request entered");
    concurrent->another_device=true;
    check(parallel->list(parallel->open(u"\\")).size()==2,"Additional device is observed");
    auto second=std::async(std::launch::async,[&]{return parallel->list(parent);});
    concurrent->release.release();
    check(first.get().size()==ListingDevice::count&&second.get().size()==ListingDevice::count,"Additional device preserves active directory requests");
    check(concurrent->listings==4,"Additional device does not duplicate a pending directory request");
    concurrent->another_device=false;

    std::this_thread::sleep_for(1100ms);concurrent->block=true;
    auto pending=std::async(std::launch::async,[&]{return parallel->list(parent);});
    check(concurrent->entered.try_acquire_for(5s),"Directory request entered");
    concurrent->connected=false;check(parallel->list(parallel->open(u"\\")).empty(),"Disconnect during directory enumeration");
    concurrent->release.release();
    check(rejected([&]{pending.get();}),"Disconnected directory result is rejected");
    concurrent->connected=true;concurrent->removed=true;std::this_thread::sleep_for(1100ms);
    check(parallel->list(parallel->open(u"\\")).size()==1,"Reconnect after pending enumeration");
    auto new_parent=parallel->open(u"\\phone\\storage\\photos");
    check(parallel->list(new_parent).size()==ListingDevice::count-1,"Old enumeration cannot replace the new device snapshot");
    std::cout<<"PASS large device metadata, explicit refresh, source replacement, archive attributes, concurrent enumeration and reconnect\n";
    return 0;
}catch(std::exception const& e){std::cerr<<e.what()<<'\n';return 1;}}
