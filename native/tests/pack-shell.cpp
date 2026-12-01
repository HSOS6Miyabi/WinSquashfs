// SPDX-License-Identifier: GPL-3.0-only
#define UNICODE
#define _UNICODE
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <cwchar>
#include <vector>
#include <ole2.h>
#include <shellapi.h>
#include <cstring>

static HRESULT AddDropFiles(IDataObject* data,int count,wchar_t** paths)
{
    SIZE_T units=1;
    for(int i=0;i<count;++i)units+=wcslen(paths[i])+1;
    HGLOBAL block=GlobalAlloc(GMEM_MOVEABLE|GMEM_ZEROINIT,sizeof(DROPFILES)+units*sizeof(wchar_t));
    if(!block)return E_OUTOFMEMORY;
    auto* drop=static_cast<DROPFILES*>(GlobalLock(block));
    if(!drop){GlobalFree(block);return E_OUTOFMEMORY;}
    drop->pFiles=sizeof(DROPFILES);
    drop->fWide=TRUE;
    auto* cursor=reinterpret_cast<wchar_t*>(reinterpret_cast<BYTE*>(drop)+drop->pFiles);
    for(int i=0;i<count;++i){
        SIZE_T length=wcslen(paths[i])+1;
        std::memcpy(cursor,paths[i],length*sizeof(wchar_t));
        cursor+=length;
    }
    GlobalUnlock(block);
    FORMATETC format{CF_HDROP,nullptr,DVASPECT_CONTENT,-1,TYMED_HGLOBAL};
    STGMEDIUM medium{};
    medium.tymed=TYMED_HGLOBAL;
    medium.hGlobal=block;
    HRESULT hr=data->SetData(&format,&medium,TRUE);
    if(FAILED(hr))GlobalFree(block);
    return hr;
}

int wmain(int argc,wchar_t **argv)
{
    if(argc<3)return 1;
    const bool selected=wcscmp(argv[1],L"--server-paste-selection")==0;
    const bool paste=selected||wcscmp(argv[1],L"--server-paste")==0;
    if(paste&&argc<4)return 1;
    const int first=paste?3:1;
    HRESULT hr=OleInitialize(nullptr);
    if(FAILED(hr))return 2;
    const CLSID clsid=paste?CLSID{0xa0bd4e92,0x67d5,0x4f50,{0x9d,0xc7,0xa1,0x61,0x8d,0xe8,0x2a,0x63}}:CLSID{0x57ab2c11,0x7881,0x46eb,{0x9a,0xf8,0x33,0x19,0x4e,0xdf,0x60,0x71}};
    std::vector<PIDLIST_ABSOLUTE> absolute;
    std::vector<PCUITEMID_CHILD> children;
    PIDLIST_ABSOLUTE parent=nullptr;
    IDataObject *data=nullptr,*old_clipboard=nullptr,*destination_data=nullptr;
    PIDLIST_ABSOLUTE target=nullptr;
    bool clipboard_changed=false;
    IShellExtInit *init=nullptr;
    IContextMenu *menu=nullptr;
    HMENU popup=nullptr;
    int result=3;
    const wchar_t* stage=L"Parse source items";
    do {
        if(paste){
            stage=L"Create clipboard file selection";
            hr=SHCreateDataObject(nullptr,0,nullptr,nullptr,IID_IDataObject,reinterpret_cast<void**>(&data));
            if(FAILED(hr))break;
            hr=AddDropFiles(data,argc-first,argv+first);
            if(FAILED(hr))break;
        }else{
            for(int i=first;i<argc;++i){
                PIDLIST_ABSOLUTE path=nullptr;
                hr=SHParseDisplayName(argv[i],nullptr,&path,0,nullptr);
                if(FAILED(hr))break;
                absolute.push_back(path);
                children.push_back(ILFindLastID(path));
            }
            if(absolute.size()!=static_cast<size_t>(argc-first))break;
            stage=L"Clone source parent";
            parent=ILCloneFull(absolute[0]);
            if(!parent||!ILRemoveLastID(parent))break;
            stage=L"Create selection data object";
            hr=SHCreateDataObject(parent,static_cast<UINT>(children.size()),children.data(),nullptr,IID_IDataObject,reinterpret_cast<void**>(&data));
            if(FAILED(hr))break;
        }
        stage=L"Create shell extension";
        hr=CoCreateInstance(clsid,nullptr,CLSCTX_INPROC_SERVER,IID_IShellExtInit,reinterpret_cast<void**>(&init));
        if(FAILED(hr))break;
        if(paste){
            if(!selected){
                stage=L"Parse destination folder";
                hr=SHParseDisplayName(argv[2],nullptr,&target,0,nullptr);
                if(FAILED(hr)){
                    // A filesystem path can be valid even when this Shell cannot
                    // construct an absolute PIDL for its network provider.
                    std::fwprintf(stdout,L"Destination PIDL unavailable (0x%08lx); testing selected-directory context\n",static_cast<unsigned long>(hr));
                    if(target){ILFree(target);target=nullptr;}
                }
            }
            if(!target){
                stage=L"Create destination directory selection";
                hr=SHCreateDataObject(nullptr,0,nullptr,nullptr,IID_IDataObject,reinterpret_cast<void**>(&destination_data));
                if(FAILED(hr))break;
                hr=AddDropFiles(destination_data,1,argv+2);
                if(FAILED(hr))break;
            }
            (void)OleGetClipboard(&old_clipboard);
            stage=L"Set clipboard selection";
            hr=OleSetClipboard(data);
            if(FAILED(hr))break;
            clipboard_changed=true;
        }
        stage=L"Initialize context menu";
        hr=init->Initialize(paste?target:parent,paste?destination_data:data,nullptr);
        if(FAILED(hr))break;
        stage=L"Query IContextMenu";
        hr=init->QueryInterface(IID_IContextMenu,reinterpret_cast<void**>(&menu));
        if(FAILED(hr))break;
        popup=CreatePopupMenu();
        stage=L"Populate context menu";
        hr=menu->QueryContextMenu(popup,0,1,100,CMF_NORMAL);
        if(FAILED(hr)||HRESULT_CODE(hr)!=1)break;
        CMINVOKECOMMANDINFO command={};
        command.cbSize=sizeof(command);
        command.lpVerb=MAKEINTRESOURCEA(0);
        command.nShow=SW_SHOWNORMAL;
        stage=L"Invoke context menu command";
        hr=menu->InvokeCommand(&command);
        if(FAILED(hr))break;
        result=0;
        if(paste)std::fwprintf(stdout,L"PASS registered COM paste: %ls\n",target?L"folder background":L"selected directory");
    } while(false);
    if(result)std::fwprintf(stderr,L"Shell command failed at %ls (HRESULT=0x%08lx)\n",stage,static_cast<unsigned long>(hr));
    if(popup)DestroyMenu(popup);
    if(menu)menu->Release();
    if(init)init->Release();
    if(clipboard_changed)(void)OleSetClipboard(old_clipboard);
    if(old_clipboard)old_clipboard->Release();
    if(destination_data)destination_data->Release();
    if(target)ILFree(target);
    if(data)data->Release();
    if(parent)ILFree(parent);
    for(auto p:absolute)ILFree(p);
    OleUninitialize();
    return result;
}
