// SPDX-License-Identifier: GPL-3.0-only
#include "projection.hpp"
#include "windows_name_allocator.hpp"
#include "decoder_backend.hpp"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <future>
#include <map>
#include <list>
#include <mutex>
#include <set>
#include <unordered_map>
namespace archivefs {
struct DeviceNodeState {
    std::shared_ptr<std::atomic<bool>> epoch;
    std::shared_ptr<const DeviceNodeState> parent;
    RemoteObject object;
    std::uint64_t generation=0;
    mutable std::atomic<bool> valid{true};
    mutable std::atomic<std::shared_ptr<std::atomic<bool>>> directory;
    bool active()const noexcept{
        for(auto node=this;node;node=node->parent.get())if(!node->valid.load()||!node->epoch->load())return false;
        return true;
    }
};
namespace {
using Clock=std::chrono::steady_clock;
using DataCache=ConcurrentCache<std::string,std::byte>;
using namespace std::chrono_literals;
constexpr auto lookup_lifetime=30s;
struct StaleDirectory {};
template<class F>auto current_directory(F operation){
    for(unsigned attempt=0;attempt<3;++attempt)try{return operation();}catch(StaleDirectory const&){}
    throw DeviceFailure(DeviceError::timeout,"Device directory changed during lookup");
}
bool eq(std::u16string_view a,std::u16string_view b){WindowsNameLess less;return !less(a,b)&&!less(b,a);}
std::vector<std::u16string> split(std::u16string_view path){
    std::vector<std::u16string> parts;
    while(!path.empty()){
        auto end=path.find_first_of(u"\\/");
        auto part=path.substr(0,end);
        if(!part.empty()){
            if(part==u"."||part==u".."||part.size()>255||part.find_first_of(u"<>:\"|?*")!=part.npos)throw std::invalid_argument("invalid device path");
            parts.emplace_back(part);
        }
        if(end==path.npos)break;
        path.remove_prefix(end+1);
    }
    return parts;
}
std::u16string append(std::u16string_view path,std::u16string_view name){
    std::u16string out(path);if(out.empty()||out.back()!=u'\\')out+=u'\\';out+=name;return out;
}
template<class T>class SnapshotCache {
    struct Entry{
        std::shared_future<std::shared_ptr<const T>> future;
        Clock::time_point loaded=Clock::time_point::max(),used=Clock::now();
    };
    std::mutex mutex_;
    std::unordered_map<std::string,std::shared_ptr<Entry>> entries_;
    Clock::time_point sweep_{};
public:
    template<class Loader>std::shared_ptr<const T> get(std::string key,Loader loader,Clock::duration max_age=1s){
        std::shared_future<std::shared_ptr<const T>> future;
        std::shared_ptr<std::promise<std::shared_ptr<const T>>> producer;
        std::shared_ptr<Entry> entry;
        {
            std::lock_guard lock(mutex_);
            auto now=Clock::now();
            if(now>=sweep_){
                std::erase_if(entries_,[&](auto const& item){return item.second->loaded!=Clock::time_point::max()&&now-item.second->loaded>=lookup_lifetime;});
                sweep_=now+1s;
            }
            if(auto it=entries_.find(key);it!=entries_.end()){
                entry=it->second;
                if(entry->loaded==Clock::time_point::max()||now-entry->loaded<max_age){
                    entry->used=now;future=entry->future;
                }else entries_.erase(it);
            }
            if(!future.valid()){
                if(entries_.size()>=512){
                    auto oldest=entries_.end();
                    for(auto it=entries_.begin();it!=entries_.end();++it)
                        if(it->second->loaded!=Clock::time_point::max()&&
                            (oldest==entries_.end()||it->second->used<oldest->second->used))oldest=it;
                    if(oldest==entries_.end())throw DeviceFailure(DeviceError::timeout,"Too many concurrent device directory requests");
                    entries_.erase(oldest);
                }
                producer=std::make_shared<std::promise<std::shared_ptr<const T>>>();future=producer->get_future().share();
                entry=std::make_shared<Entry>();entry->future=future;
                entries_.emplace(key,entry);
            }
        }
        if(!producer)return future.get();
        try{
            auto value=std::make_shared<const T>(loader());
            {std::lock_guard lock(mutex_);entry->loaded=Clock::now();producer->set_value(value);}
            return value;
        }catch(...){
            auto error=std::current_exception();
            {std::lock_guard lock(mutex_);producer->set_exception(error);
                if(auto it=entries_.find(key);it!=entries_.end()&&it->second==entry)entries_.erase(it);}
            std::rethrow_exception(error);
        }
    }
};
std::string key_for(std::string_view device,std::string_view object){
    std::string key(device);key+='\0';key+=object;return key;
}
template<class T>struct Named {std::u16string name;T value;};
template<class T>std::vector<Named<T>> names(std::vector<T> items){
    std::sort(items.begin(),items.end(),[](auto const& a,auto const& b){return a.id<b.id;});
    std::set<std::u16string,WindowsNameLess> used;
    WindowsNameAllocator<WindowsNameLess> allocator;
    std::vector<Named<T>> result;
    result.reserve(items.size());
    for(auto& item:items){
        auto base=encode_windows_name(item.name.empty()?item.id:item.name);
        auto name=allocator.allocate(std::move(base),[&](const auto& candidate){return used.contains(candidate);});
        used.insert(name);
        result.push_back({std::move(name),std::move(item)});
    }
    std::sort(result.begin(),result.end(),[](auto const& a,auto const& b){return WindowsNameLess{}(a.name,b.name);});
    return result;
}
template<class T>auto find_name(const std::vector<Named<T>>& entries,std::u16string_view name){
    auto it=std::lower_bound(entries.begin(),entries.end(),name,
        [](auto const& item,auto value){return WindowsNameLess{}(item.name,value);});
    return it!=entries.end()&&eq(it->name,name)?it:entries.end();
}
bool online(const RemoteDevice& device){return device.state=="device"||device.state=="online";}
using DeviceEpoch=std::shared_ptr<std::atomic<bool>>;
struct ObjectSnapshot {
    std::vector<Named<RemoteObject>> entries;
    DeviceEpoch epoch,current;
    std::shared_ptr<const DeviceNodeState> directory;
};
bool same_object(const RemoteObject& a,const RemoteObject& b)noexcept{
    return a.id==b.id&&a.name==b.name&&a.size==b.size&&a.modified==b.modified&&a.revision==b.revision&&a.directory==b.directory;
}
bool same_node(const RemoteObject& a,const RemoteObject& b)noexcept{
    // Directory timestamps change when children are added or removed.
    return a.directory&&b.directory?a.id==b.id&&a.name==b.name&&a.revision==b.revision:same_object(a,b);
}
std::atomic<std::uint64_t> next_generation{0};
std::uint64_t index(std::string_view id){std::uint64_t v=14695981039346656037ULL;for(unsigned char c:id){v^=c;v*=1099511628211ULL;}return v?v:1;}
class RemoteSource final:public RandomAccessSource,public std::enable_shared_from_this<RemoteSource> {
    class Session final:public ReadSession {
    public:
        explicit Session(std::shared_ptr<const RemoteSource> owner):owner_(std::move(owner)){owner_->validate();}
        void read_exact(std::uint64_t offset,std::span<std::byte> data)const override{owner_->read(offset,data,{});}
        void read_exact_progress(std::uint64_t offset,std::span<std::byte> data,const SeekProgress& progress)const override{owner_->read(offset,data,progress);}
        void finish()override{owner_->validate();}
    private:std::shared_ptr<const RemoteSource> owner_;
    };
public:
    RemoteSource(std::shared_ptr<DeviceProvider> provider,std::shared_ptr<DataCache> cache,std::string device,std::shared_ptr<const DeviceNodeState> state)
        :provider_(std::move(provider)),cache_(std::move(cache)),device_(std::move(device)),object_(state->object),
         state_(std::move(state)),key_(std::to_string(++next_generation)){}
    const std::string& generation()const noexcept{return key_;}
    const std::string& object_id()const noexcept{return object_.id;}
    bool matches(const RemoteObject& object)const noexcept{
        return !source_changed()&&same_object(object,object_);
    }
    void invalidate()const noexcept{invalid_.store(true);}
    std::uint64_t size()const noexcept override{return object_.size;}
    std::string filename()const override{return object_.name;}
    std::unique_ptr<ReadSession> begin_read()const override{return std::make_unique<Session>(shared_from_this());}
    bool source_changed()const noexcept override{return invalid_.load()||!state_->active();}
    void validate_path()const override{validate();}
    void validate()const override{
        if(source_changed())throw DeviceFailure(DeviceError::offline,"Device file generation is no longer valid");
        if(!needs_validation())return;
        std::lock_guard lock(mutex_);
        if(source_changed())throw DeviceFailure(DeviceError::offline,"Device file generation is no longer valid");
        if(!needs_validation())return;
        try{
            auto now=provider_->stat(device_,object_.id);
            if(now.directory||now.size!=object_.size||now.modified!=object_.modified||now.revision!=object_.revision)
                throw DeviceFailure(DeviceError::missing,"Device file was replaced or modified");
        }catch(DeviceFailure const& error){invalidate_directory(error.code());throw;}
        catch(...){invalidate_directory();throw;}
        if(source_changed())throw DeviceFailure(DeviceError::offline,"Device file generation is no longer valid");
        next_check_.store((Clock::now()+1s).time_since_epoch().count());
    }
private:
    std::shared_ptr<DeviceProvider> provider_;
    std::shared_ptr<DataCache> cache_;
    std::string device_;
    RemoteObject object_;
    std::shared_ptr<const DeviceNodeState> state_;
    std::string key_;
    mutable std::mutex mutex_;
    mutable std::atomic<bool> invalid_{false};
    mutable std::atomic<Clock::duration::rep> next_check_{0};
    bool needs_validation()const noexcept{return Clock::now().time_since_epoch().count()>=next_check_.load();}
    void invalidate_directory(DeviceError error=DeviceError::missing)const noexcept{
        invalidate();
        if(error==DeviceError::offline||error==DeviceError::unavailable)state_->epoch->store(false);
        if(auto current=state_->directory.load())current->store(false);
    }
    void read_device(std::uint64_t offset,std::span<std::byte> output,const SeekProgress& progress)const{
        try{provider_->read_exact_progress(device_,object_.id,offset,output,progress);}
        catch(const DeviceFailure& error){invalidate_directory(error.code());throw;}
        if(source_changed())throw DeviceFailure(DeviceError::offline,"Device file generation is no longer valid");
    }
    void read(std::uint64_t offset,std::span<std::byte> output,const SeekProgress& progress)const{
        if(offset>size()||output.size()>size()-offset)throw std::out_of_range("device read outside file");
        validate();
        constexpr std::uint64_t page_size=512u<<10;
        // Large requests bypass the page cache. Random reads coalesce.
        if(output.size()>=page_size){read_device(offset,output,progress);validate();return;}
        while(!output.empty()){
            auto page=offset/page_size;
            auto start=page*page_size;
            auto inside=static_cast<std::size_t>(offset-start);
            auto length=static_cast<std::size_t>(std::min(page_size,size()-start));
            auto count=std::min(output.size(),length-inside);
            auto data=cache_->get(key_+":"+std::to_string(page),[&]{
                DataCache::Buffer bytes(length);read_device(start,bytes,progress);return bytes;
            });
            std::copy_n(data->data()+inside,count,output.data());offset+=count;output=output.subspan(count);
            if(progress)progress(offset);
        }
        validate();
    }
};
// Reuse live file generations across independent filesystem opens. A bounded
// LRU owns recent sources; their page keys cannot collide with retired sources.
class SourceCache {
    struct Entry {
        std::string device,parent;
        std::shared_ptr<RemoteSource> source;
        std::list<std::string>::iterator position;
    };
    std::mutex mutex_;
    std::map<std::string,DeviceEpoch> epochs_;
    std::unordered_map<std::string,std::weak_ptr<DeviceNodeState>> nodes_;
    std::unordered_map<std::string,std::weak_ptr<std::atomic<bool>>> directories_;
    std::list<std::string> recent_;
    std::unordered_map<std::string,Entry> sources_;
    static constexpr std::size_t limit_=1024;
public:
    void observe(const std::vector<RemoteDevice>& devices){
        std::lock_guard lock(mutex_);
        std::set<std::string> available;
        for(auto const& d:devices)if(online(d))available.insert(d.id);
        for(auto it=epochs_.begin();it!=epochs_.end();){
            if(!available.contains(it->first)||!it->second->load()){it->second->store(false);it=epochs_.erase(it);}
            else ++it;
        }
        for(auto const& id:available)if(!epochs_.contains(id))epochs_.emplace(id,std::make_shared<std::atomic<bool>>(true));
        for(auto it=sources_.begin();it!=sources_.end();){
            if(it->second.source->source_changed()){recent_.erase(it->second.position);it=sources_.erase(it);}
            else ++it;
        }
    }
    bool connected(std::string_view device){
        std::lock_guard lock(mutex_);auto it=epochs_.find(std::string(device));
        return it!=epochs_.end()&&it->second->load();
    }
    void observe(std::string_view device,const std::shared_ptr<const DeviceNodeState>& directory,const std::vector<RemoteObject>& objects,const DeviceEpoch& version){
        std::unordered_map<std::string_view,const RemoteObject*> current;
        for(auto const& object:objects)current.emplace(object.id,&object);
        std::lock_guard lock(mutex_);
        if(!directory->active())throw DeviceFailure(DeviceError::offline,"Device directory is no longer available");
        auto const& parent=directory->object.id;auto const& epoch=directory->epoch;
        auto key=key_for(device,parent);
        if(auto previous=directories_[key].lock())previous->store(false);
        directories_[key]=version;
        for(auto it=nodes_.begin();it!=nodes_.end();){
            auto node=it->second.lock();
            if(!node){it=nodes_.erase(it);continue;}
            if(node->epoch==epoch&&node->parent&&node->parent->object.id==parent){
                auto found=current.find(node->object.id);
                if(found==current.end()||!same_node(node->object,*found->second))node->valid.store(false);
                else node->directory.store(version);
            }
            ++it;
        }
        std::erase_if(directories_,[](auto const& entry){return entry.second.expired();});
        for(auto it=sources_.begin();it!=sources_.end();){
            auto& entry=it->second;
            if(entry.device==device&&entry.parent==parent){
                auto found=current.find(entry.source->object_id());
                if(found==current.end()||!entry.source->matches(*found->second)){
                    entry.source->invalidate();recent_.erase(entry.position);it=sources_.erase(it);continue;
                }
            }
            ++it;
        }
    }
    std::shared_ptr<const DeviceNodeState> node(const std::string& device,std::shared_ptr<const DeviceNodeState> parent,
        const RemoteObject& object,const ObjectSnapshot* snapshot=nullptr){
        std::lock_guard lock(mutex_);
        auto epoch=epochs_.find(device);
        if(epoch==epochs_.end()||(parent&&!parent->active())||(snapshot&&epoch->second!=snapshot->epoch))
            throw DeviceFailure(DeviceError::offline,"Device is no longer connected");
        if(snapshot&&!snapshot->current->load())throw StaleDirectory{};
        auto key=key_for(device,object.id);
        if(auto existing=nodes_[key].lock()){
            if(existing->active()&&existing->parent==parent&&same_node(existing->object,object))return existing;
            existing->valid.store(false);
        }
        auto result=std::make_shared<DeviceNodeState>();result->epoch=epoch->second;result->parent=std::move(parent);result->object=object;
        result->generation=++next_generation;
        if(snapshot)result->directory.store(snapshot->current);
        nodes_[key]=result;return result;
    }
    std::shared_ptr<RemoteSource> get(const std::shared_ptr<DeviceProvider>& provider,
        const std::shared_ptr<DataCache>& cache,const std::string& device,const std::string& parent,const std::shared_ptr<const DeviceNodeState>& state){
        std::lock_guard lock(mutex_);
        auto epoch=epochs_.find(device);
        if(epoch==epochs_.end()||epoch->second!=state->epoch||!state->active())throw StaleDirectory{};
        auto const& object=state->object;
        auto key=key_for(device,object.id);
        if(auto it=sources_.find(key);it!=sources_.end()){
            if(it->second.source->matches(object)){
                it->second.parent=parent;
                recent_.splice(recent_.begin(),recent_,it->second.position);
                return it->second.source;
            }
            it->second.source->invalidate();
            recent_.erase(it->second.position);
            sources_.erase(it);
        }
        auto source=std::make_shared<RemoteSource>(provider,cache,device,state);
        recent_.push_front(key);
        try{sources_.emplace(key,Entry{device,parent,source,recent_.begin()});}
        catch(...){recent_.pop_front();throw;}
        if(sources_.size()>limit_){sources_.erase(recent_.back());recent_.pop_back();}
        return source;
    }
};
class Devices final:public Projection {
public:
    Devices(std::shared_ptr<DeviceProvider> provider,std::shared_ptr<ImagePool> pool,std::u16string id,std::function<void(const DeviceFailure&)> unavailable)
        :provider_(std::move(provider)),pool_(std::move(pool)),id_(std::move(id)),unavailable_(std::move(unavailable)),cache_(std::make_shared<DataCache>(64u<<20)){}
    ProjectedNodePtr open(std::u16string_view path)const override{
        return current_directory([&]{return open_path(path,false);});
    }
    ProjectedNodePtr open_metadata(std::u16string_view path)const override{
        return current_directory([&]{return open_path(path,true);});
    }
private:
    ProjectedNodePtr open_path(std::u16string_view path,bool metadata)const{
        auto parts=split(path);
        auto devices=enumerate(parts.empty()?1s:lookup_lifetime);
        if(parts.empty())return root();
        auto device=find_name(*devices,parts[0]);
        if(device==devices->end()||!online(device->value)||!sources_.connected(device->value.id)){
            auto age=device!=devices->end()&&online(device->value)?0s:1s;
            devices=enumerate(age);device=find_name(*devices,parts[0]);
        }
        if(device==devices->end())return {};
        if(!online(device->value)){
            auto code=device->value.state=="unauthorized"?DeviceError::permission:DeviceError::offline;
            throw DeviceFailure(code,"Device "+device->value.id+": "+device->value.state);
        }
        auto node=device_node(*device);
        for(std::size_t i=1;i<parts.size();++i){
            if(!node->info.directory)return {};
            auto objects=enumerate_objects(node,lookup_lifetime);
            auto it=find_name(objects->entries,parts[i]);
            if(it==objects->entries.end()){
                objects=enumerate_objects(node);it=find_name(objects->entries,parts[i]);
            }
            if(it==objects->entries.end())return {};
            node=object_node(node,*it,*objects,true,metadata&&i+1==parts.size());
            if(metadata&&i+1==parts.size())return node;
            if(node->source&&(is_image_extension(node->name)||i+1<parts.size())){
                {
                    // Every source generation has its own archive key. Reconnected
                    // devices cannot reuse an earlier decoded image.
                    auto source=std::static_pointer_cast<const RemoteSource>(node->source);
                    auto key=id_+u":device:"+to_utf16(source->generation());
                    std::shared_ptr<ImagePool::Lease> lease;
                    try{lease=pool_->acquire_source(std::move(key),node->source,id_+node->path);}
                    catch(const UnknownArchiveFormat&){if(i+1<parts.size())return {};continue;}
                    std::u16string remainder;
                    for(std::size_t j=i+1;j<parts.size();++j)remainder=append(remainder,parts[j]);
                    return project_archive(pool_,std::move(lease),{},node->path,remainder);
                }
            }
        }
        return node;
    }
public:
    std::vector<ProjectedNodePtr> list(const ProjectedNodePtr& directory)const override{
        return current_directory([&]{return list_directory(directory);});
    }
private:
    std::vector<ProjectedNodePtr> list_directory(const ProjectedNodePtr& directory)const{
        if(!directory||!directory->info.directory)throw std::invalid_argument("not a device directory");
        validate(directory);
        if(directory->archive)return list_projected_archive(directory);
        std::vector<ProjectedNodePtr> result;
        if(directory->device_id.empty()){
            for(auto& d:*enumerate())result.push_back(device_node(d));
        }else{
            auto objects=enumerate_objects(directory);
            for(auto& o:objects->entries)result.push_back(object_node(directory,o,*objects,false));
        }
        return result;
    }
public:
    std::uint64_t capacity()const override{return 1ULL<<40;}
    void validate(const ProjectedNodePtr& node)const override{
        if(!node)throw std::invalid_argument("missing projected node");
        if(node->archive){Projection::validate(node);return;}
        // Directory snapshots supply file attributes. Content reads validate
        // the remote identity through RemoteSource::begin_read.
        if((node->device&&!node->device->active())||(node->source&&node->source->source_changed()))
            throw DeviceFailure(DeviceError::offline,"Device file generation is no longer valid");
    }
private:
    std::shared_ptr<DeviceProvider> provider_;std::shared_ptr<ImagePool> pool_;
    std::u16string id_;std::function<void(const DeviceFailure&)> unavailable_;
    std::shared_ptr<DataCache> cache_;
    mutable SourceCache sources_;
    mutable SnapshotCache<std::vector<Named<RemoteDevice>>> devices_;
    mutable SnapshotCache<ObjectSnapshot> objects_;
    std::shared_ptr<const std::vector<Named<RemoteDevice>>> enumerate(Clock::duration max_age=1s)const{
        try{return devices_.get("",[&]{
            try{auto list=provider_->devices();sources_.observe(list);return names(std::move(list));}
            catch(...){sources_.observe({});throw;}
        },max_age);}
        catch(DeviceFailure const& e){if(unavailable_&&(e.code()==DeviceError::unavailable||e.code()==DeviceError::timeout))try{unavailable_(e);}catch(...){}throw;}
    }
    std::shared_ptr<const ObjectSnapshot> enumerate_objects(const ProjectedNodePtr& directory,Clock::duration max_age=1s)const{
        if(!directory->device||!directory->device->active())throw DeviceFailure(DeviceError::offline,"Device directory is no longer available");
        auto const& device=directory->device_id;auto const& object=directory->object_id;
        auto key=key_for(device,object)+":"+std::to_string(directory->device->generation);
        auto load=[&]{
            std::vector<RemoteObject> list;
            try{list=provider_->children(device,object);}
            catch(DeviceFailure const& error){
                if(error.code()==DeviceError::offline||error.code()==DeviceError::unavailable)directory->device->epoch->store(false);
                throw;
            }
            auto current=std::make_shared<std::atomic<bool>>(true);
            sources_.observe(device,directory->device,list,current);
            return ObjectSnapshot{names(std::move(list)),directory->device->epoch,std::move(current),directory->device};
        };
        auto result=objects_.get(key,load,max_age);
        if(!result->current->load())result=objects_.get(key,load,0s);
        return result;
    }
    ProjectedNodePtr root()const{
        auto n=std::make_shared<ProjectedNode>();n->path=u"\\";n->synthetic=true;n->info={true,0,0,1};return n;
    }
    ProjectedNodePtr device_node(Named<RemoteDevice> const& device)const{
        auto n=std::make_shared<ProjectedNode>();n->name=device.name;n->path=append(u"\\",n->name);n->device_id=device.value.id;n->object_id=provider_->root_id();
        if(online(device.value))n->device=sources_.node(n->device_id,{},RemoteObject{n->object_id,device.value.name,true,0,0,{}});
        n->info={true,0,0,index(n->device_id)};return n;
    }
    ProjectedNodePtr object_node(ProjectedNodePtr const& parent,Named<RemoteObject> const& object,const ObjectSnapshot& snapshot,bool opened,bool metadata=false)const{
        auto n=std::make_shared<ProjectedNode>();auto const& o=object.value;n->name=object.name;n->path=append(parent->path,n->name);
        n->device_id=parent->device_id;n->object_id=o.id;
        n->device=sources_.node(n->device_id,parent->device,o,&snapshot);
        n->info={o.directory,o.directory?0:o.size,o.modified,index(key_for(n->device_id,n->object_id))};
        if(!o.directory){
            if(opened)n->source=sources_.get(provider_,cache_,n->device_id,parent->object_id,n->device);
            if((!opened||metadata)&&is_image_extension(n->name)){n->info.directory=true;n->info.size=0;}
        }
        return n;
    }
};
}
std::vector<DeviceListing> list_connected_devices(const std::shared_ptr<DeviceProvider>& provider){
    if(!provider)throw std::invalid_argument("missing device provider");
    std::vector<DeviceListing> result;
    for(auto& d:names(provider->devices()))result.push_back({std::move(d.name),std::move(d.value)});
    return result;
}
std::shared_ptr<Projection> device_projection(std::shared_ptr<DeviceProvider> provider,std::shared_ptr<ImagePool> pool,
    std::u16string id,std::function<void(const DeviceFailure&)> unavailable){
    if(!provider||!pool)throw std::invalid_argument("missing device projection");
    return std::make_shared<Devices>(std::move(provider),std::move(pool),std::move(id),std::move(unavailable));
}
}
