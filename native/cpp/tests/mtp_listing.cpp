// SPDX-License-Identifier: GPL-3.0-only
#define ARCHIVEFS_MTP_LISTING_TEST
#include "../mtp_provider.cpp"
#include <condition_variable>
#include <stdexcept>

namespace {
using namespace archivefs;
constexpr GUID test_context{};
enum class Mode { split, partial_failure, incomplete_failure, incomplete_success, property_errors, unsupported, stalled, progressing };
struct Scenario {
    std::size_t count=10;
    Mode mode=Mode::split;
    std::size_t partial=8;
    std::atomic<unsigned> enumerations{0},next_calls{0},bulk_calls{0},starts{0},cancels{0},single_calls{0};
    std::atomic<unsigned> late_callbacks_rejected{0};
    std::chrono::milliseconds enumeration_delay{1},single_delay{2};
    std::uint64_t version=1;
    std::map<std::size_t,HRESULT> single_errors;
};
void require(bool value,std::string_view message){if(!value)throw std::runtime_error(std::string(message));}
std::wstring object_id(std::size_t i){return L"object-"+std::to_wstring(i);}
std::wstring object_name(std::size_t i){return (i%16==0?L"folder-":L"file-")+std::to_wstring(i)+(i%16==0?L"":L".bin");}
ComPtr<IPortableDeviceValues> object_values(std::size_t i,unsigned fields,std::uint64_t version){
    auto result=create<IPortableDeviceValues>(CLSID_PortableDeviceValues);
    check(result->SetStringValue(WPD_OBJECT_ID,object_id(i).c_str()),"Set test object ID");
    if(fields&1){
        check(result->SetStringValue(WPD_OBJECT_NAME,L"display name"),"Set test display name");
        check(result->SetStringValue(WPD_OBJECT_ORIGINAL_FILE_NAME,object_name(i).c_str()),"Set test filename");
    }
    if(fields&2)check(result->SetGuidValue(WPD_OBJECT_CONTENT_TYPE,i%16==0?WPD_CONTENT_TYPE_FOLDER:WPD_CONTENT_TYPE_GENERIC_FILE),"Set test content type");
    if(fields&4){
        check(result->SetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE,100+i+version),"Set test size");
        auto revision=L"revision-"+std::to_wstring(i)+L"-"+std::to_wstring(version);
        check(result->SetStringValue(WPD_OBJECT_PERSISTENT_UNIQUE_ID,revision.c_str()),"Set test revision");
        PROPVARIANT date;PropVariantInit(&date);date.vt=VT_DATE;date.date=45292;
        check(result->SetValue(WPD_OBJECT_DATE_MODIFIED,&date),"Set test modified date");
    }
    if(fields&8){
        check(result->SetErrorValue(WPD_OBJECT_ORIGINAL_FILE_NAME,E_FAIL),"Set test unavailable filename");
        check(result->SetErrorValue(WPD_OBJECT_SIZE,E_FAIL),"Set test unavailable size");
    }
    if(fields&16)check(result->SetUnsignedLargeIntegerValue(WPD_OBJECT_SIZE,100+i+version),"Set test size without optional metadata");
    if(fields&32){
        check(result->SetStringValue(WPD_OBJECT_NAME,object_name(i).c_str()),"Set test alternate filename");
        check(result->SetErrorValue(WPD_OBJECT_ORIGINAL_FILE_NAME,E_NOTIMPL),"Set test original filename result");
        check(result->SetErrorValue(WPD_OBJECT_DATE_MODIFIED,E_NOTIMPL),"Set test modified date result");
        check(result->SetErrorValue(WPD_OBJECT_PERSISTENT_UNIQUE_ID,E_NOTIMPL),"Set test persistent ID result");
    }
    return result;
}
class ObjectIDs final:public RuntimeClass<RuntimeClassFlags<ClassicCom>,IEnumPortableDeviceObjectIDs> {
public:
    explicit ObjectIDs(std::shared_ptr<Scenario> state):state_(std::move(state)){}
    HRESULT STDMETHODCALLTYPE Next(ULONG requested,LPWSTR* ids,ULONG* fetched)override{
        if(!ids||!fetched)return E_POINTER;
        ++state_->next_calls;std::this_thread::sleep_for(state_->enumeration_delay);*fetched=0;
        while(*fetched<requested&&position_<state_->count){
            auto id=object_id(position_);auto bytes=(id.size()+1)*sizeof(wchar_t);
            auto copy=static_cast<PWSTR>(CoTaskMemAlloc(bytes));if(!copy)return E_OUTOFMEMORY;
            std::memcpy(copy,id.c_str(),bytes);ids[(*fetched)++]=copy;++position_;
        }
        return *fetched==requested?S_OK:S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Skip(ULONG count)override{position_+=std::min<std::size_t>(count,state_->count-position_);return S_OK;}
    HRESULT STDMETHODCALLTYPE Reset()override{position_=0;return S_OK;}
    HRESULT STDMETHODCALLTYPE Clone(IEnumPortableDeviceObjectIDs**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Cancel()override{return S_OK;}
private:
    std::shared_ptr<Scenario> state_;std::size_t position_=0;
};
class Properties final:public RuntimeClass<RuntimeClassFlags<ClassicCom>,IPortableDeviceProperties,IPortableDevicePropertiesBulk> {
public:
    explicit Properties(std::shared_ptr<Scenario> state):state_(std::move(state)){}
    ~Properties(){thread_.request_stop();wake_.notify_all();}
    HRESULT STDMETHODCALLTYPE GetSupportedProperties(LPCWSTR,IPortableDeviceKeyCollection**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetPropertyAttributes(LPCWSTR,REFPROPERTYKEY,IPortableDeviceValues**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetValues(LPCWSTR id,IPortableDeviceKeyCollection* requested,IPortableDeviceValues** values)override{
        try{
            if(!id||!values)return E_POINTER;
            verify_keys(requested);++state_->single_calls;std::this_thread::sleep_for(state_->single_delay);
            auto index=static_cast<std::size_t>(std::stoull(std::wstring(id).substr(7)));
            if(auto it=state_->single_errors.find(index);it!=state_->single_errors.end())return it->second;
            return object_values(index,7,state_->version).CopyTo(values);
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE SetValues(LPCWSTR,IPortableDeviceValues*,IPortableDeviceValues**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Delete(LPCWSTR,IPortableDeviceKeyCollection*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Cancel()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE QueueGetValuesByObjectList(IPortableDevicePropVariantCollection* ids,IPortableDeviceKeyCollection* requested,IPortableDevicePropertiesBulkCallback* callback,GUID* context)override{
        try{
            ++state_->bulk_calls;verify_keys(requested);
            if(state_->mode==Mode::unsupported)return E_NOTIMPL;
            if(!ids||!callback||!context)return E_POINTER;
            DWORD count=0;check(ids->GetCount(&count),"Count test bulk IDs");
            require(count==state_->count,"Bulk request must contain every enumerated ID");
            for(DWORD i=0;i<count;++i){
                PROPVARIANT identifier;PropVariantInit(&identifier);check(ids->GetAt(i,&identifier),"Read test bulk ID");
                bool correct=identifier.vt==VT_LPWSTR&&identifier.pwszVal&&std::wstring_view(identifier.pwszVal)==object_id(i);
                PropVariantClear(&identifier);require(correct,"Bulk IDs must retain enumeration order");
            }
            callback_=callback;*context=test_context;return S_OK;
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE QueueGetValuesByObjectFormat(REFGUID,LPCWSTR,DWORD,IPortableDeviceKeyCollection*,IPortableDevicePropertiesBulkCallback*,GUID*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE QueueSetValuesByObjectList(IPortableDeviceValuesCollection*,IPortableDevicePropertiesBulkCallback*,GUID*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Start(REFGUID context)override{
        try{
            ++state_->starts;if(!callback_)return E_UNEXPECTED;
            check(callback_->OnStart(context),"Start test bulk callback");
            if(state_->mode==Mode::progressing){
                auto callback=callback_;
                thread_=std::jthread([this,callback](std::stop_token stop){
                    auto apartment=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
                    if(FAILED(apartment)){callback->OnEnd(test_context,apartment);return;}
                    struct Apartment{~Apartment(){CoUninitialize();}}guard;
                    HRESULT status=S_OK;
                    try{
                        if(!pause(stop,6s))return;
                        send(callback.Get(),state_->count,1);
                        if(!pause(stop,6s))return;
                        send(callback.Get(),state_->count,2);send(callback.Get(),state_->count,4);
                    }catch(...){status=E_FAIL;}
                    callback->OnEnd(test_context,status);
                });
                return S_OK;
            }
            if(state_->mode==Mode::incomplete_failure||state_->mode==Mode::incomplete_success){
                send(callback_.Get(),1,7);
                auto values=create<IPortableDeviceValuesCollection>(CLSID_PortableDeviceValuesCollection);
                auto attributes=object_values(1,2|16,state_->version);
                check(values->Add(attributes.Get()),"Append test incomplete object");
                check(callback_->OnProgress(context,values.Get()),"Report test incomplete properties");
                callback_->OnEnd(context,state_->mode==Mode::incomplete_failure?E_FAIL:S_OK);
            }else if(state_->mode==Mode::property_errors){
                send(callback_.Get(),state_->count,2|16|32);callback_->OnEnd(context,E_FAIL);
            }else if(state_->mode==Mode::split){
                send(callback_.Get(),state_->count,1);send(callback_.Get(),state_->count,2);
                send(callback_.Get(),state_->count,4);send(callback_.Get(),state_->count,8);
                callback_->OnEnd(context,S_OK);
            }else{
                send(callback_.Get(),std::min(state_->partial,state_->count),7);
                if(state_->mode==Mode::partial_failure)callback_->OnEnd(context,E_FAIL);
            }
            return S_OK;
        }catch(...){return E_FAIL;}
    }
    HRESULT STDMETHODCALLTYPE Cancel(REFGUID context)override{
        ++state_->cancels;thread_.request_stop();wake_.notify_all();
        if(callback_){
            auto values=create<IPortableDeviceValuesCollection>(CLSID_PortableDeviceValuesCollection);
            auto attributes=object_values(0,7,state_->version);values->Add(attributes.Get());
            if(callback_->OnProgress(context,values.Get())==HRESULT_FROM_WIN32(ERROR_CANCELLED))++state_->late_callbacks_rejected;
            callback_->OnEnd(context,HRESULT_FROM_WIN32(ERROR_CANCELLED));callback_.Reset();
        }
        return S_OK;
    }
private:
    std::shared_ptr<Scenario> state_;ComPtr<IPortableDeviceKeyCollection> keys_;
    ComPtr<IPortableDevicePropertiesBulkCallback> callback_;
    std::mutex wait_mutex_;std::condition_variable wake_;std::jthread thread_;
    void verify_keys(IPortableDeviceKeyCollection* requested){
        require(requested!=nullptr,"Listing must request explicit property keys");
        DWORD count=0;check(requested->GetCount(&count),"Count test property keys");require(count==7,"Listing must request the seven metadata properties");
        if(keys_)require(keys_.Get()==requested,"Property key collections must be reused within a session");else keys_=requested;
    }
    bool pause(std::stop_token stop,std::chrono::milliseconds duration){
        std::unique_lock lock(wait_mutex_);return !wake_.wait_for(lock,duration,[&]{return stop.stop_requested();});
    }
    void send(IPortableDevicePropertiesBulkCallback* callback,std::size_t count,unsigned fields){
        for(std::size_t begin=0;begin<count;begin+=64){
            auto values=create<IPortableDeviceValuesCollection>(CLSID_PortableDeviceValuesCollection);
            for(std::size_t i=begin;i<std::min(begin+64,count);++i){auto attributes=object_values(i,fields,state_->version);check(values->Add(attributes.Get()),"Append test bulk value");}
            check(callback->OnProgress(test_context,values.Get()),"Report test bulk progress");
        }
    }
};
class SingleProperties final:public RuntimeClass<RuntimeClassFlags<ClassicCom>,IPortableDeviceProperties> {
public:
    explicit SingleProperties(Properties* properties):properties_(properties){}
    HRESULT STDMETHODCALLTYPE GetSupportedProperties(LPCWSTR,IPortableDeviceKeyCollection**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetPropertyAttributes(LPCWSTR,REFPROPERTYKEY,IPortableDeviceValues**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetValues(LPCWSTR id,IPortableDeviceKeyCollection* keys,IPortableDeviceValues** values)override{return properties_->GetValues(id,keys,values);}
    HRESULT STDMETHODCALLTYPE SetValues(LPCWSTR,IPortableDeviceValues*,IPortableDeviceValues**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Delete(LPCWSTR,IPortableDeviceKeyCollection*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Cancel()override{return S_OK;}
private:
    ComPtr<Properties> properties_;
};
class Content final:public RuntimeClass<RuntimeClassFlags<ClassicCom>,IPortableDeviceContent> {
public:
    explicit Content(std::shared_ptr<Scenario> state):state_(std::move(state)){}
    HRESULT STDMETHODCALLTYPE EnumObjects(DWORD,LPCWSTR,IPortableDeviceValues*,IEnumPortableDeviceObjectIDs** ids)override{
        ++state_->enumerations;return Make<ObjectIDs>(state_).CopyTo(ids);
    }
    HRESULT STDMETHODCALLTYPE Properties(IPortableDeviceProperties**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Transfer(IPortableDeviceResources**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE CreateObjectWithPropertiesOnly(IPortableDeviceValues*,LPWSTR*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE CreateObjectWithPropertiesAndData(IPortableDeviceValues*,IStream**,DWORD*,LPWSTR*)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Delete(DWORD,IPortableDevicePropVariantCollection*,IPortableDevicePropVariantCollection**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE GetObjectIDsFromPersistentUniqueIDs(IPortableDevicePropVariantCollection*,IPortableDevicePropVariantCollection**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Cancel()override{return S_OK;}
    HRESULT STDMETHODCALLTYPE Move(IPortableDevicePropVariantCollection*,LPCWSTR,IPortableDevicePropVariantCollection**)override{return E_NOTIMPL;}
    HRESULT STDMETHODCALLTYPE Copy(IPortableDevicePropVariantCollection*,LPCWSTR,IPortableDevicePropVariantCollection**)override{return E_NOTIMPL;}
private:
    std::shared_ptr<Scenario> state_;
};
struct Fixture {
    std::shared_ptr<Scenario> state=std::make_shared<Scenario>();
    ComPtr<Properties> bulk=Make<Properties>(state);
    ComPtr<IPortableDeviceProperties> properties;
    ComPtr<Content> content=Make<Content>(state);
    std::unique_ptr<Session> session;
    explicit Fixture(bool bulk_supported=true){
        if(bulk_supported)properties=bulk.Get();else properties=Make<SingleProperties>(bulk.Get());
        session=std::make_unique<Session>(content.Get(),properties.Get());
    }
};
void verify(std::vector<RemoteObject> const& items,std::size_t count,std::uint64_t version=1){
    require(items.size()==count,"Directory must contain every readable object");
    for(std::size_t i=0;i<count;++i){
        require(items[i].id==utf8(object_id(i)),"Directory order or ID is incorrect");
        require(items[i].name==utf8(object_name(i)),"Filename must include properties from earlier callbacks");
        require(items[i].directory==(i%16==0),"Directory classification is incorrect");
        require(items[i].size==(i%16==0?0:100+i+version),"File size is incorrect");
        require(items[i].revision=="revision-"+std::to_string(i)+"-"+std::to_string(version),"Revision must include properties from later callbacks");
        require(items[i].modified>0,"Modified date must include properties from later callbacks");
    }
}
void split_properties(){
    Fixture f;f.state->count=2048;auto started=Clock::now();unsigned progress=0;
    auto items=f.session->list("parent",[&]{++progress;});verify(items,2048);
    require(f.state->next_calls==5,"2048 objects must use four 512-ID batches and one end check");
    require(f.state->bulk_calls==1&&f.state->single_calls==0,"Split bulk properties must not trigger per-object reads");
    require(progress>=4,"Enumeration progress must be reported");
    auto elapsed=std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-started).count();
    std::cout<<"PASS MTP split properties: 2048 objects, 5 Next calls, 1 bulk call, 0 GetValues calls, "<<elapsed<<" ms\n";
    ++f.state->version;auto current=f.session->stat("object-1");
    require(f.state->single_calls==1&&current.size==103&&current.revision=="revision-1-2","Explicit stat must read current metadata");
    std::cout<<"PASS MTP explicit metadata refresh\n";
}
void partial_failure(){
    Fixture f;f.state->mode=Mode::partial_failure;
    verify(f.session->list("parent"),10);
    require(f.state->single_calls==2,"A failed bulk request must retain eight complete objects and fetch only two missing objects");
    verify(f.session->list("another-parent"),10);
    require(f.state->bulk_calls==1&&f.state->single_calls==12,"A failed bulk request must observe its retry interval");
    std::cout<<"PASS MTP partial bulk result: 8 retained objects, 2 GetValues calls; retry interval honored\n";
}
void incomplete_metadata(){
    Fixture f;f.state->count=2;f.state->mode=Mode::incomplete_failure;
    auto items=f.session->list("parent");verify(items,2);
    require(f.state->single_calls==1,"An interrupted object without optional metadata must be fetched again");
    require(items[1].name=="file-1.bin"&&items[1].modified==1704067200&&items[1].revision=="revision-1-1","Fallback must supply the filename, modified date and persistent ID");
    Fixture success;success.state->count=2;success.state->mode=Mode::incomplete_success;
    items=success.session->list("parent");
    require(items.size()==2&&success.state->single_calls==0,"Successful bulk retrieval must retain optional-property compatibility");
    require(items[1].name=="object-1"&&items[1].size==102&&items[1].modified==0&&items[1].revision=="object-1","Successfully omitted optional properties must retain their defaults");
    std::cout<<"PASS MTP interrupted optional metadata: 1 GetValues call restores filename/date/revision; successful omissions remain compatible\n";
}
void reported_property_errors(){
    Fixture f;f.state->count=2;f.state->mode=Mode::property_errors;
    auto items=f.session->list("parent");
    require(items.size()==2&&f.state->single_calls==0,"Explicit results for all requested keys must avoid per-object reads after bulk failure");
    for(std::size_t i=0;i<items.size();++i){
        require(items[i].id==utf8(object_id(i))&&items[i].name==utf8(object_name(i)),"Reported filename errors must use the alternate name");
        require(items[i].directory==(i==0)&&items[i].size==(i==0?0:102),"Required properties must remain intact");
        require(items[i].modified==0&&items[i].revision==items[i].id,"Explicit optional-property errors must use supported defaults");
    }
    std::cout<<"PASS MTP explicit property errors: all 7 keys reported, alternate filenames retained, 0 GetValues calls\n";
}
void unsupported_bulk(){
    Fixture f;f.state->mode=Mode::unsupported;
    verify(f.session->list("parent"),10);verify(f.session->list("another-parent"),10);
    require(f.state->bulk_calls==1&&f.state->starts==0&&f.state->single_calls==20,"Unsupported bulk operations must be attempted only once per session");
    Fixture single(false);verify(single.session->list("parent"),10);
    require(single.state->bulk_calls==0&&single.state->single_calls==10,"A device without the bulk interface must use GetValues directly");
    std::cout<<"PASS MTP unsupported bulk and single-object fallback\n";
}
void fallback_errors(){
    Fixture f;f.state->mode=Mode::partial_failure;
    f.state->single_errors[8]=HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);f.state->single_errors[9]=E_NOTIMPL;
    verify(f.session->list("parent"),8);require(f.state->single_calls==2,"Only unresolved properties may be fetched");
    Fixture denied;denied.state->mode=Mode::unsupported;denied.state->single_errors[0]=E_ACCESSDENIED;
    try{denied.session->list("parent");throw std::runtime_error("Permission failure must be reported");}
    catch(DeviceFailure const& error){require(error.code()==DeviceError::permission,"Permission error classification must be preserved");}
    std::cout<<"PASS MTP missing, unsupported and permission results\n";
}
void empty_directory(){
    Fixture f;f.state->count=0;verify(f.session->list("empty"),0);
    require(f.state->next_calls==1&&f.state->bulk_calls==0&&f.state->single_calls==0,"Empty directories must not issue property reads");
    std::cout<<"PASS MTP empty directory\n";
}
void continuing_progress(){
    Fixture f;f.state->count=8;f.state->mode=Mode::progressing;unsigned progress=0;
    auto started=Clock::now();verify(f.session->list("parent",[&]{++progress;}),8);
    auto elapsed=Clock::now()-started;
    require(elapsed>=12s&&elapsed<20s,"The simulated slow bulk operation must complete while progress continues");
    require(f.state->single_calls==0&&f.state->cancels==0&&progress>=3,"Continuing bulk progress must avoid cancellation and per-object fallback");
    std::cout<<"PASS MTP continuing progress: 12 seconds, 0 GetValues calls, 0 cancellations\n";
}
void stalled_bulk(){
    Fixture f;f.state->mode=Mode::stalled;auto started=Clock::now();
    verify(f.session->list("parent"),10);auto elapsed=Clock::now()-started;
    require(elapsed>=bulk_idle_timeout&&elapsed<15s,"A stalled bulk operation must stop at its idle timeout");
    require(f.state->single_calls==2&&f.state->cancels==1,"Stalled bulk results must be preserved before cancellation");
    require(f.state->late_callbacks_rejected==1,"Late callbacks must be rejected after results are consumed");
    started=Clock::now();verify(f.session->list("another-parent"),10);
    require(Clock::now()-started<5s&&f.state->bulk_calls==1,"A second directory must not repeat the stalled bulk wait");
    std::cout<<"PASS MTP stalled bulk: 8 retained objects, 2 GetValues calls; subsequent listing skips bulk wait\n";
}
}
int main(){
    auto apartment=CoInitializeEx(nullptr,COINIT_MULTITHREADED);
    if(FAILED(apartment)){std::cerr<<"Cannot initialize COM for MTP listing tests\n";return 1;}
    struct Apartment{~Apartment(){CoUninitialize();}}guard;
    try{
        split_properties();partial_failure();incomplete_metadata();reported_property_errors();unsupported_bulk();fallback_errors();empty_directory();continuing_progress();stalled_bulk();
        std::cout<<"PASS MTP listing performance and property retrieval tests\n";return 0;
    }catch(std::exception const& error){std::cerr<<"FAIL MTP listing: "<<error.what()<<'\n';return 1;}
}
