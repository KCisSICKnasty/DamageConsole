// Fallout 4 1.10.163 (OG), F4SE. All offsets below are RVAs for this runtime only.
#include "f4se_common/f4se_version.h"
#include "f4se/PluginAPI.h"
#include "f4se/GameThreads.h"
#include "f4se/GameReferences.h"
#include "f4se/GameAPI.h"
#include "f4se/GameData.h"
#include "f4se/GameRTTI.h"
#include "f4se/GameExtraData.h"
#include "f4se/PapyrusNativeFunctions.h"
#include <deque>
#include <atomic>
#include <string>
#include <vector>
#include <unordered_map>
#include <mutex>
#include <memory>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <utility>
#include <ShlObj.h>
#pragma comment(lib,"shell32.lib")

namespace dc {
using U=uint32_t;
using Ptr=uintptr_t;
using Ref=TESObjectREFR;
using AV=ActorValueInfo;
using Str=std::string;
const Ptr base=(Ptr)GetModuleHandleW(nullptr);
F4SETaskInterface* tasks;
template<class T> T field(const void* p,size_t n){
    T value; memcpy(&value,(const char*)p+n,sizeof(T));return value;
}
struct Hit {
    char impact[0x40];
    U from,to,source,pad;
    void* attack;
    TESForm* weapon;
    void* instance;
    void* effect;
    void* spell;
    void* vats;
    TESForm* ammo;
    void* types;
    float hp,total,physical,limb,block,removed,typedRemoved;
    U stagger;
    float sneak,bonus,push,reflect,crit;
    U flags,slot,material,part;
};
static_assert(offsetof(Hit,hp)==0x90 && offsetof(Hit,flags)==0xc4 && offsetof(Hit,part)==0xd0);
template<class... A> Str msg(const char* fmt,A... args){
    int n=snprintf(nullptr,0,fmt,args...);
    Str s(n,' ');snprintf(s.data(),s.size()+1,fmt,args...);return s;
}
// The record's namespace and its source list answer different questions.
// BSStaticArray stores a 32-bit element count plus alignment padding.
Str provenance(TESForm* form){
    U id=form->formID, upper=id>>24;
    auto& mods=(*g_dataHandler)->modList;
    auto& list=upper==0xfe?mods.lightMods:mods.loadedMods;
    U index=upper==0xfe?((id>>12)&0xfff):upper;
    auto file=index<list.count?list.entries[index]:nullptr;
    if(file&&!file->IsFormInMod(id))file=nullptr;
    auto files=form->unk08;
    U count=files?field<U>(files,8):0;
    auto last=count&&files->entries?files->entries[count-1]:nullptr;
    Str text=msg("%08X | 归属 %s",id,file?file->name:"动态/未知");
    if(last&&last!=file)text+=msg(" | 来源末项 %s",last->name);
    else if(!last&&file)text+=" | 覆盖未知";
    return text;
}
Str label(TESForm* form){
    if(!form)return "无";
    auto full=DYNAMIC_CAST(form,TESForm,TESFullName);
    auto name=full?full->name.c_str():nullptr;
    if(!name||!*name)name=form->GetEditorID();
    return msg("%s [%s]",name&&*name?name:"未命名",provenance(form).c_str());
}
std::atomic<unsigned long long> sequence{0};
std::atomic<U> session{1};
// A single HP lane. Only use a factor when the observed endpoints
// reproduce the native float operation. Other steps are signed net deltas.
struct Formula {
    Str expression,order;
    float value=0;
    bool sum=false;
    void at(const char* stage,float next){
        if(expression.empty()){
            expression=msg("%.6g",next);
            order=stage;
        }else if(next!=value){
            expression+=msg(next<value?" − %.6g":" + %.6g",next<value?double(value)-next:double(next)-value);
            order+=" → ";order+=stage;
            sum=true;
        }
        value=next;
    }
    void multiply(const char* stage,float factor,float next,U divisor=0){
        if(expression.empty()||value*factor!=next){at(stage,next);return;}
        if(factor!=1){
            if(sum)expression="("+expression+")";
            expression+=divisor?msg(" ÷ %u",divisor):msg(" × %.6g",factor);
            order+=" → ";order+=stage;
            sum=false;
        }
        value=next;
    }
};
struct Log {
    Formula math;
    Str formula;
    float partFactor=1;
    U requests=0;
    void finish(float start,float end){
        if(requests>1){
            line("多次生命请求，分项见上文，简式仅列窗口净变化");
            math=Formula{};
        }
        if(!math.expression.empty())line("简式顺序  "+math.order+"（加减为阶段净差）");
        formula="简式  ";
        if(!math.expression.empty()){
            formula+=requests==1?"请求伤害 ":"阶段伤害 ";
            formula+=math.expression+msg(" ≈ %.6g | ",math.value);
        }
        formula+=msg("窗口净扣血 %.9g − %.9g ≈ %.9g",start,end,double(start)-end);
    }
    unsigned long long id=++sequence;
    U generation=session.load();
    Str summary;
    Str locationName;
    std::vector<Str> lines;
    Hit* hit=nullptr;
    Ref* target=nullptr;
    bool requested=false;
    bool sneakEntered=false;
    float chance=0;
    bool chanceKnown=false;
    bool gotCrit=false,gotCount=false;
    float extraHP=0,extraPhysical=0;
    U projectileCount=0;
    float lastPhysical=0;
    U path=0;
    float last=0, healthLoss=0;
    void line(Str s){lines.emplace_back(std::move(s));}
    void change(const char* what,float before,float after){
        line(msg("%s  %.9g → %.9g (%+.9g)",what,before,after,after-before));
    }
    void compare(const char* what,float expected,float actual){
        if(expected!=actual)change(what,expected,actual);
    }
    void addition(Hit* h,float action){
        if(!gotCrit)return;
        auto lane=[&](const char* name,float before,float extra,float actual){
            float expected=before*action+extra;
            line(msg("%s追加复算 %.9g × %.9g %+.9g = %.9g | 实测 %.9g",
                name,before,action,extra,expected,actual));
            compare("  复算至实测，差异未解析",expected,actual);
        };
        lane("生命",last,extraHP,h->hp);
        lane("物理",lastPhysical,extraPhysical,h->physical);
    }
    void step(const char* what,Hit* h){
        math.at(what,h->hp);
        line(msg("%s  生命伤害 %.9g | 物理 %.9g",what,h->hp,h->physical));
        last=h->hp;lastPhysical=h->physical;
    }
};
// Only the main thread touches the backlog. F4SE runs newly queued tasks in
// the same pass, so retry through a one-shot timer after the engine can flush.
namespace output {
PTP_TIMER timer;
std::deque<Str> pending;
U generation=0;
bool waiting=false;
void drain();
struct Retry final:ITaskDelegate {
    void Run() override {waiting=false;drain();}
};
void CALLBACK wake(PTP_CALLBACK_INSTANCE,void*,PTP_TIMER){
    tasks->AddTask(new Retry);
}
bool append(const Str& chunk){
    auto console=*g_console;
    if(!console)return false;
    // 1262F50 takes this recursive lock before checking BSString length.
    auto& lock=*reinterpret_cast<SimpleLock*>(base+0x5adb540);
    lock.Lock();
    bool fits=field<uint16_t>(console,0x10)+chunk.size()<0xfffe;
    if(fits)CALL_MEMBER_FN(console,Print)(chunk.c_str());
    lock.Release();
    return fits;
}
void drain(){
    while(!pending.empty()){
        if(generation!=session.load()){pending.clear();return;}
        if(!append(pending.front())){
            if(!waiting){
                waiting=true;
                LARGE_INTEGER delay;
                delay.QuadPart=-300000; // 30 ms, relative
                FILETIME due{delay.LowPart,DWORD(delay.HighPart)};
                SetThreadpoolTimer(timer,&due,0,0);
            }
            return;
        }
        pending.pop_front();
    }
}
void publish(U epoch,Str text){
    if(epoch!=session.load())return;
    if(generation!=epoch){pending.clear();generation=epoch;}
    text+='\n';
    constexpr size_t limit=32768;
    size_t start=0;
    while(text.size()-start>limit){
        size_t end=start+limit;
        auto line=text.find_last_of('\n',end-1);
        if(line!=Str::npos&&line>=start)end=line+1;
        else while(end>start&&(text[end]&0xc0)==0x80)--end;
        if(end==start)end=start+limit; // malformed byte stream
        pending.emplace_back(text,start,end-start);
        start=end;
    }
    if(start)text.erase(0,start);
    pending.push_back(std::move(text));
    drain();
}
}
// Append a complete UTF-8 report before the console splits it into chunks.
// Only the main-thread Print task writes reports, never history queries.
namespace journal {
HANDLE file=INVALID_HANDLE_VALUE;
bool started=false;
DWORD append(const Str& body,U generation){
    if(file==INVALID_HANDLE_VALUE){
        wchar_t docs[MAX_PATH];
        HRESULT hr=SHGetFolderPathW(nullptr,CSIDL_PERSONAL,nullptr,SHGFP_TYPE_CURRENT,docs);
        if(FAILED(hr))return DWORD(hr);
        std::wstring path=std::wstring(docs)+L"\\My Games\\Fallout4\\F4SE\\DamageConsole.log";
        file=CreateFileW(path.c_str(),FILE_APPEND_DATA,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
                         nullptr,OPEN_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return GetLastError();
    }
    SYSTEMTIME t;GetLocalTime(&t);
    Str entry=started?"":"\n===== DamageConsole 0.1.8 =====\n";
    entry+=msg("[%04u-%02u-%02u %02u:%02u:%02u.%03u | PID %lu | 读档 %u]\n",
        t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,t.wMilliseconds,GetCurrentProcessId(),generation);
    entry+=body;
    entry+="\n\n";
    DWORD bytes=0;
    if(entry.size()>MAXDWORD)return ERROR_FILE_TOO_LARGE;
    if(WriteFile(file,entry.data(),DWORD(entry.size()),&bytes,nullptr)&&bytes==entry.size()){
        started=true;
        return ERROR_SUCCESS;
    }
    DWORD code=bytes?ERROR_WRITE_FAULT:GetLastError();
    CloseHandle(file);
    file=INVALID_HANDLE_VALUE;
    return code?code:ERROR_WRITE_FAULT;
}
}
// Only immutable text crosses into the console history, never game objects.
struct Report {
    unsigned long long id;
    U generation;
    Str summary;
    std::vector<Str> lines;
    Str formula;
    void print(bool fresh=false) const {
        Str text=msg("===== 伤害 #%llu =====\n",id);
        for(const auto& s:lines){text+=s;text+='\n';}
        text+=msg("#%llu | %s",id,summary.c_str());
        if(!formula.empty())text+="\n"+formula;
        if(fresh){
            DWORD code=journal::append(text,generation);
            if(code){
                Str warning=msg("DamageConsole.log 写入失败 #%llu | 错误 0x%08lX",id,code);
                OutputDebugStringA(warning.c_str());
                output::publish(generation,std::move(warning));
            }
        }
        output::publish(generation,std::move(text));
    }
};
constexpr size_t capacity=256,pageSize=8;
// Called only by the F4SE main-thread queue. Load messages may arrive on
// another thread; they invalidate generations without touching this container.
std::deque<Report>& currentHistory(U generation){
    static std::deque<Report> entries;
    if(!entries.empty()&&entries.front().generation!=generation)entries.clear();
    return entries;
}
struct Print final:ITaskDelegate {
    Report data;
    explicit Print(Log&& v):data{v.id,v.generation,std::move(v.summary),std::move(v.lines),std::move(v.formula)}{}
    void Run() override {
        if(data.generation!=session.load())return;
        auto& history=currentHistory(data.generation);
        data.print(true);
        if(history.size()==capacity)history.pop_front();
        history.push_back(std::move(data));
    }
};
void emit(Log&& l){
    if(l.summary.empty())l.summary=l.lines.back();
    tasks->AddTask(new Print(std::move(l)));
}
struct Recall final:ITaskDelegate {
    U generation=session.load();
    bool list;
    SInt32 arg;
    Recall(bool index,SInt32 n):list(index),arg(n){}
    void Run() override {
        if(generation!=session.load())return;
        auto& history=currentHistory(generation);
        if(history.empty()){output::publish(generation,"当前读档后还没有伤害明细");return;}
        if(!list){
            if(arg==0){history.back().print();return;}
            for(const auto& report:history)
                if(arg>0&&report.id==static_cast<unsigned long long>(arg)){report.print();return;}
            output::publish(generation,"未找到该编号。查看最近记录 cgf \"DamageConsole.ListHits\" 1");
            return;
        }
        auto pages=(history.size()+pageSize-1)/pageSize;
        if(arg<1||size_t(arg)>pages){output::publish(generation,msg("请输入页码 1 至 %u",unsigned(pages)));return;}
        Str text=msg("最近命中 | 第 %d/%u 页 | 从新到旧\n",arg,unsigned(pages));
        auto start=(size_t(arg)-1)*pageSize;
        for(auto i=start;i<history.size()&&i<start+pageSize;++i){
            const auto& report=history[history.size()-1-i];
            text+=msg("#%llu | %s\n",report.id,report.summary.c_str());
        }
        text+="查看明细 cgf \"DamageConsole.ShowHit\" 编号  (0 表示最新)";
        output::publish(generation,std::move(text));
    }
};
void listHits(StaticFunctionTag*,SInt32 n){tasks->AddTask(new Recall(true,n));}
void showHit(StaticFunctionTag*,SInt32 n){tasks->AddTask(new Recall(false,n));}
bool bindHistory(VirtualMachine* vm){
    vm->RegisterFunction(new NativeFunction1<StaticFunctionTag,void,SInt32>("ListHits","DamageConsole",listHits,vm));
    vm->RegisterFunction(new NativeFunction1<StaticFunctionTag,void,SInt32>("ShowHit","DamageConsole",showHit,vm));
    return true;
}
thread_local Log* active=nullptr;
struct Scope {
    Log* previous;
    explicit Scope(Log* v):previous(std::exchange(active,v)){}
    ~Scope(){active=previous;}
};
using Book=std::unordered_map<Hit*,Log>;
thread_local Book built;
std::mutex queueLock;
Book queued;
std::unordered_map<void*,BGSPerk*> perks;
AV* health(){return field<AV*>(((void*(*)())(base+0x6b1f0))(),0xd8);}
float hp(Ref* a){return a->actorValueOwner.GetValue(health());}
struct PreviousCall {U expected;Ptr actual;const Str* note;};
thread_local PreviousCall prior{};
void recordRedirect(const Str& note);
template<U addr,class R=void,class... A> R original(A... args){
    // Consume the chain for this call only. Recursive hits have independent sites.
    Ptr destination=base+addr;
    if(prior.expected==addr){
        auto previous=std::exchange(prior,PreviousCall{});
        destination=previous.actual;
        recordRedirect(*previous.note);
    }
    return reinterpret_cast<R(*)(A...)>(destination)(args...);
}
// A projectile may miss or pierce several targets. Keep the launch attached
// to that live projectile until its cleanup, never to the last shot or frame.
struct Assembly;
struct Reading {
    bool present;
    double value;
    bool operator==(Reading b)const{return present==b.present&&value==b.value;}
    Str text()const{return present?msg("%.9g",value):"无条目";}
};
struct Launch {
    std::shared_ptr<const Assembly> assembly;
    std::vector<std::pair<size_t,Reading>> laterChanges;
    U generation=session.load();
    std::vector<Str> rows;
    struct Attachment {
        U id;unsigned rank;bool disabled;
        bool operator==(const Attachment& b)const{return id==b.id&&rank==b.rank&&disabled==b.disabled;}
    };
    std::vector<Attachment> mods;
    bool matched=false;
    float damage=0;
};
using Attachments=std::vector<Launch::Attachment>;
Attachments readMods(BGSObjectInstanceExtra* extra){
    Attachments ids;
    auto data=extra->data;
    if(!data||!data->forms)return ids;
    for(size_t i=0;i<data->blockSize/sizeof(*data->forms);++i){
        auto& entry=data->forms[i];
        ids.push_back({entry.formId,field<unsigned char>(&entry,5),field<unsigned char>(&entry,6)!=0});
    }
    return ids;
}
// Snapshot IDs, not inventory pointers. An identical base weapon can exist
// with different attachments, so matching just the WEAP record is insufficient.
void captureMods(Launch& shot,TESForm* weapon,void* instance){
    if(!instance||!weapon||weapon->formType!=kFormType_WEAP)return;
    auto player=*g_player;
    for(auto gear:{player->equipData,player->playerEquipData}){
        if(!gear)continue;
        for(auto& slot:gear->slots){
            if(slot.item!=weapon||slot.instanceData!=instance||!slot.extraData)continue;
            auto data=slot.extraData->data;
            if(!data||!data->forms)continue;
            shot.matched=true;
            shot.mods=readMods(slot.extraData);
            return;
        }
    }
}
const char* propertyName(unsigned property){
    switch(property){
        case 28:return "基础伤害";
        case 90:return "暴击倍率";
        case 77:return "类型伤害";
        case 51:return "弹体数量";
        case 6:return "超射程伤害倍率";
        case 7:return "次要伤害";
        case 61:return "弹药";
        case 62:return "暴击效果";
        case 65:return "附魔";
        case 80:return "弹体替换";
        case 94:return "角色属性";
        default:return nullptr;
    }
}
// 3591D2 scopes one construction pass. 356490 dispatches one property,
// possibly more than once across the set/multiply/add passes. Only keep
// observed changes. No property is replayed or applied by this plugin.
Reading sample(void* instance,U prop,U type){
    switch(prop){
        case 28:return {true,double(field<uint16_t>(instance,0x132))};
        case 90:return {true,field<float>(instance,0x104)};
        case 6:return {true,field<float>(instance,0xe0)};
        case 7:return {true,field<float>(instance,0xe4)};
        case 51:{
            auto data=field<void*>(instance,0x98);
            if(data)return {true,double(field<unsigned char>(data,0x2c))};
            break;
        }
        case 77:{
            auto list=field<void*>(instance,0xb0);
            if(!list)break;
            auto rows=field<void*>(list,0);
            for(U i=0;i<field<U>(list,0x10);++i){
                auto form=field<TESForm*>(rows,i*16);
                if(form&&form->formID==type)return {true,double(field<int32_t>(rows,i*16+8))};
            }
            break;
        }
    }
    return {false,0};
}
struct Edit {U mod,property,type;Reading before,after;};
struct Assembly {
    U generation=session.load(),weapon=0;
    Attachments ids;
    std::vector<Edit> edits;
    std::vector<size_t> finalEdits;
};
struct AssemblyScope {void* instance;Assembly* result;};
thread_local AssemblyScope* assembling=nullptr;
std::mutex assemblyLock;
std::unordered_map<void*,std::shared_ptr<const Assembly>> assemblies;
Ptr applyAttachments(BGSObjectInstanceExtra* extra,void** pair,TESForm* baseForm,bool ordered){
    auto instance=*static_cast<void**>(pair[0]);
    std::shared_ptr<Assembly> a;
    if(instance&&baseForm&&baseForm->formType==kFormType_WEAP&&
       field<Ptr>(instance,0)==base+0x2c7f318){
        a=std::make_shared<Assembly>();
        a->weapon=baseForm->formID;a->ids=readMods(extra);
    }
    AssemblyScope scope{instance,a.get()};
    auto prev=std::exchange(assembling,a?&scope:nullptr);
    auto r=original<0x355ed0,Ptr>(extra,pair,baseForm,ordered);
    assembling=prev;
    if(a){
        for(size_t i=0;i<a->edits.size();++i){
            const auto& item=a->edits[i];
            size_t j=i+1;
            for(;j<a->edits.size();++j)
                if(a->edits[j].property==item.property&&a->edits[j].type==item.type)break;
            if(j==a->edits.size())a->finalEdits.push_back(i);
        }
        std::lock_guard<std::mutex> lock(assemblyLock);
        if(a->generation==session.load()&&!a->edits.empty())assemblies.insert_or_assign(instance,std::move(a));
        else assemblies.erase(instance);
    }
    return r;
}
U applyProperty(void* ctx,void* data){
    auto a=assembling;
    if(!a)return original<0x354300,U>(ctx,data);
    auto target=field<U>(data,8)&0x7ff;
    if(target!=28&&target!=90&&target!=6&&target!=7&&target!=51&&target!=77)
        return original<0x354300,U>(ctx,data);
    auto pair=field<void**>(ctx,0x18);
    auto mod=*field<TESForm**>(ctx,0x20);
    if(!mod||mod->formType!=kFormType_OMOD||field<void*>(pair[0],0)!=a->instance)
        return original<0x354300,U>(ctx,data);
    U type=target==77?field<U>(data,0):0;
    U id=mod->formID;
    auto before=sample(a->instance,target,type);
    auto r=original<0x354300,U>(ctx,data);
    auto after=sample(a->instance,target,type);
    if(!(before==after))a->result->edits.push_back({id,target,type,before,after});
    return r;
}
Ptr releaseInstance(void* instance){
    {std::lock_guard<std::mutex> lock(assemblyLock);assemblies.erase(instance);}
    return original<0x349070,Ptr>(instance);
}
void attachAssembly(Launch& shot,TESForm* weapon,void* instance){
    if(!shot.matched)return;
    std::shared_ptr<const Assembly> a;
    {
        std::lock_guard<std::mutex> lock(assemblyLock);
        auto i=assemblies.find(instance);
        if(i!=assemblies.end())a=i->second;
    }
    if(!a||a->generation!=shot.generation||a->weapon!=weapon->formID||a->ids!=shot.mods)return;
    shot.assembly=a;
    for(size_t index:a->finalEdits){
        auto& edit=a->edits[index];
        auto now=sample(instance,edit.property,edit.type);
        if(!(now==edit.after))shot.laterChanges.emplace_back(index,now);
    }
}
void describeAssembly(Log& log,const Launch& shot){
    if(!shot.matched)return;
    const auto& a=shot.assembly;
    auto& rows=log.lines;
    if(!a){
        rows.push_back("配件结算未匹配，配置不代表实际增量");
    }else{
        rows.push_back("配件实际变化（按实例处理顺序，已计入实例）");
        for(auto& e:a->edits){
            auto form=LookupFormByID(e.mod);
            rows.push_back("  "+(form?label(form):msg("配件 %08X",e.mod)));
            auto kind=e.type?msg(" [%08X]",e.type):Str{};
            auto delta=e.before.present&&e.after.present?msg(" (%+.9g)",e.after.value-e.before.value):Str{};
            rows.push_back(msg("    %s%s %s → %s%s",propertyName(e.property),kind.c_str(),
                e.before.text().c_str(),e.after.text().c_str(),delta.c_str()));
        }
        for(const auto& change:shot.laterChanges){
            auto& e=a->edits[change.first];
            auto kind=e.type?msg(" [%08X]",e.type):Str{};
            rows.push_back(msg("  %s%s 装配至发射另有变化 %s → %s，来源未知",
                propertyName(e.property),kind.c_str(),e.after.text().c_str(),change.second.text().c_str()));
        }
    }
}
Str modifier(const BGSMod::Container::Data& d){
    using D=BGSMod::Container::Data;
    auto& v=d.value;
    switch(d.op){
        case D::kOpFlag_Set_Int:return msg("设为 %d",int(v.i.v1));
        case D::kOpFlag_Add_Int:return msg("加算 %+d",int(v.i.v1));
        case D::kOpFlag_Set_Float:return msg("设为 %.9g",v.f.v1);
        case D::kOpFlag_Add_Float:return msg("加算 %+.9g",v.f.v1);
        case D::kOpFlag_Mul_Add_Float:return msg("乘加参数 (%.9g, %.9g)",v.f.v1,v.f.v2);
        case D::kOpFlag_Set_Form:return "设为 "+label(v.form);
        case D::kOpFlag_Add_Form:return "添加 "+label(v.form);
        case D::kOpFlag_Rem_Form:return "移除 "+label(v.form);
        case D::kOpFlag_Set_Form_Float:
        case D::kOpFlag_Add_Form_Float:
        case D::kOpFlag_Mul_Add_Form_Float:{
            auto ref=LookupFormByID(v.ff.formId);
            const char* op=d.op==D::kOpFlag_Set_Form_Float?"设置":d.op==D::kOpFlag_Add_Form_Float?"加算":"乘加";
            return msg("%s %.9g | ",op,v.ff.v2)+(ref?label(ref):msg("未解析 %08X",v.ff.formId));
        }
        default:return msg("操作 %02X 未解析",unsigned(d.op));
    }
}
// 1.10.163 RVA 356420: the two block descriptors follow the payload.
// Only PMOD (id 1) contains property records. OMOD (id 0) is not a property.
void describeProperties(Log& log,const BGSMod::Container& props){
    using Property=BGSMod::Container::Data;
    static_assert(sizeof(Property)==16);
    if(!props.data)return;
    const auto payload=reinterpret_cast<const unsigned char*>(props.data);
    U offset=0;
    for(U i=0;i<2;++i){
        U block=field<U>(payload+props.dataSize,i*4);
        U id=block>>24,size=block&0xffffff;
        if(id==0xff)return;
        if(size>props.dataSize-offset){log.line("    配件数据块越界，属性未解析");return;}
        if(id!=1){offset+=size;continue;}
        if(size%sizeof(Property)){log.line("    配件属性块长度异常，属性未解析");return;}
        for(U n=0;n<size;n+=sizeof(Property)){
            auto d=field<Property>(payload+offset,n);
            const U target=field<U>(&d,8)&0x7ff;
            auto name=propertyName(target);
            if(name)log.line(Str("    ")+name+" | "+modifier(d));
        }
        return;
    }
}
void describeMods(Log& log,const Launch& shot){
    if(!shot.matched){
        log.line("发射时未取得匹配实例的配件列表");
        return;
    }
    using Mod=BGSMod::Attachment::Mod;
    log.line(msg("匹配实例的配件记录 %u 项 | 以下仅列相关配置，不计入小计",unsigned(shot.mods.size())));
    for(auto attachment:shot.mods){
        auto id=attachment.id;
        auto form=LookupFormByID(id);
        if(!form||form->formType!=kFormType_OMOD){
            log.line(msg("  未解析配件记录 %08X",id));continue;
        }
        auto mod=static_cast<Mod*>(form);
        log.line(msg("  配件 %s | 等级字段 %u%s",label(mod).c_str(),attachment.rank,attachment.disabled?" | 已禁用":""));
        if(attachment.disabled)continue;
        if(!mod->targetType||mod->targetType==Mod::kTargetType_Weapon)describeProperties(log,mod->modContainer);
    }
}
std::unordered_map<void*,Launch> launches;
thread_local Launch* launching=nullptr;
void recordRedirect(const Str& note){
    if(launching)launching->rows.push_back(note);
    else if(active)active->line(note);
}
Ptr launch(void* projectile,void* input){
    auto shooter=field<Ref*>(input,0x20);
    Launch shot;
    bool ours=shooter&&shooter==*g_player&&field<void*>(input,0x30);
    auto previous=std::exchange(launching,ours?&shot:nullptr);
    auto r=original<0xfd33f0,Ptr>(projectile,input);
    launching=previous;
    if(ours){
        captureMods(shot,field<TESForm*>(projectile,0x238),field<void*>(projectile,0x240));
        attachAssembly(shot,field<TESForm*>(projectile,0x238),field<void*>(projectile,0x240));
        shot.damage=field<float>(projectile,0x228);
        shot.rows.push_back(msg("发射伤害 %.9g | 强度 %.9g → %.9g",shot.damage,
            field<float>(input,0x84),field<float>(projectile,0x218)));
        std::lock_guard<std::mutex> lock(queueLock);
        if(shot.generation==session.load())launches.insert_or_assign(projectile,std::move(shot));
    }
    return r;
}
Ptr retire(void* projectile,void* b,void* c){
    {std::lock_guard<std::mutex> lock(queueLock);launches.erase(projectile);}
    return original<0xfcc010,Ptr>(projectile,b,c);
}
float weaponAmmo(void* inst,TESForm* ammo){
    float value=original<0x34d070,float>(inst,ammo);
    if(launching){
        auto raw=field<uint16_t>(inst,0x132);
        if(ammo)launching->rows.push_back(msg("实例 %u + 弹药 %.9g → %.9g",unsigned(raw),field<float>(ammo,0x170),value));
        else launching->rows.push_back(msg("无弹药 | 实例 %u → %.9g",unsigned(raw),value));
        launching->rows.push_back(msg("基础缩放设置 ×%.9g",*(float*)(base+0x65f141+0x30c931f)));
    }
    return value;
}
float skill(void* owner,float level){
    float value=original<0x65ef90,float>(owner,level);
    if(launching)launching->rows.push_back(msg("技能值 %.9g → 技能系数 ×%.9g",level,value));
    return value;
}
float projectileDamage(Ref* shooter,void* inst,TESForm* ammo,float stat,float scale){
    if(launching)launching->rows.push_back(msg("发射计算参数 %.9g | 传入倍率 ×%.9g",stat,scale));
    float value=original<0x65f030,float>(shooter,inst,ammo,stat,scale);
    if(launching)launching->rows.push_back(msg("发射公式返回 %.9g",value));
    return value;
}
U countProjectiles(Hit* h){
    if(!h->weapon)return 1;
    auto firing=h->instance?field<void*>(h->instance,0x98):nullptr;
    if(!firing)firing=field<void*>(h->weapon,0x230);
    return firing?field<unsigned char>(firing,0x2c):*(unsigned char*)(base+0xfbeb71+0x1cc04db);
}
template<U fn,class... A> Ptr build(Hit* h,Ref* attacker,Ref* target,void* context,A... args){
    built.erase(h);
    bool player=attacker && attacker==*g_player;
    std::unique_ptr<Log> l;
    if(player){
        l=std::make_unique<Log>();l->hit=h;l->target=target;l->path=fn;
        if constexpr(fn==0xfbea70){
            Launch snapshot;
            bool found=false;
            {
                std::lock_guard<std::mutex> lock(queueLock);
                auto i=launches.find(context);
                if(i!=launches.end()){snapshot=i->second;found=true;}
            }
            if(!found)l->line("发射记录缺失，从命中时弹道数值开始");
            else {
                describeMods(*l,snapshot);
                describeAssembly(*l,snapshot);
                for(auto& row:snapshot.rows)l->line(std::move(row));
                float arrival=field<float>(context,0x228);
                l->math.at("发射",snapshot.damage);
                if(arrival!=snapshot.damage)l->change("飞行期间变化，来源未解析",snapshot.damage,arrival);
            }
            l->math.at("弹道输入",field<float>(context,0x228));
            l->line(msg("弹道输入 %.9g | 弹道系数 %.9g",field<float>(context,0x228),field<float>(context,0x218)));
        } else if constexpr(fn==0xfbef10) l->line("爆炸命中");
        else l->line("近战/直接命中");
    }
    Scope guard(l.get());
    auto r=original<fn,Ptr>(h,attacker,target,context,args...);
    if(l && !(h->flags&0x6000)){
        if(h->weapon && h->weapon->formType==kFormType_WEAP){
            auto data=(char*)h->weapon+0x198;
            auto instance=h->instance?h->instance:data;
            l->lines.insert(l->lines.begin(),msg("武器记录基础 %u | 实例基础 %u | 发射数量字段 %u",
                unsigned(field<uint16_t>(data,0x132)),unsigned(field<uint16_t>(instance,0x132)),
                l->gotCount?l->projectileCount:countProjectiles(h)));
        }
        if(l->last!=h->hp)l->change("剩余调整，来源未解析",l->last,h->hp);
        l->step("命中计算结束",h);
        built.insert_or_assign(h,std::move(*l));
    }
    return r;
}
Hit* copyHit(Hit* dst,Hit* src){
    auto r=original<0xfbde80,Hit*>(dst,src);
    auto it=built.find(src);
    std::lock_guard<std::mutex> lock(queueLock);
    queued.erase(dst);
    if(it!=built.end()&&it->second.generation==session.load()){
        auto& l=it->second;
        if(l.last!=dst->hp)l.change("计算至入队，来源未解析",l.last,dst->hp);
        l.hit=dst;l.last=dst->hp;l.target=nullptr;
        queued.emplace(dst,std::move(l));built.erase(it);
    }
    return r;
}
void releaseQueued(Hit* h){
    Book::node_type node;
    {std::lock_guard<std::mutex> lock(queueLock);node=queued.extract(h);}
    if(!node.empty()){
        node.mapped().line("任务释放，未进入目标处理。没有可报告的生命变化。");
        emit(std::move(node.mapped()));
    }
    original<0xfbdef0>(h);
}
void releaseBuilt(Hit* h){built.erase(h);original<0xfbdef0>(h);}
Ptr process(Ref* a,Hit* h){
    Book::node_type node;
    {std::lock_guard<std::mutex> lock(queueLock);node=queued.extract(h);}
    Scope guard(node.empty()?nullptr:&node.mapped());
    if(!active)return original<0xe01630,Ptr>(a,h);
    auto& l=*active;l.target=a;
    auto targetName=CALL_MEMBER_FN(a,GetReferenceName)();
    l.lines.insert(l.lines.begin(),{
        msg("玩家 → %s [%08X]",targetName?targetName:"未命名",a->formID),
        "目标基础记录 "+label(a->baseForm),"武器 "+label(h->weapon),"弹药 "+label(h->ammo)});
    if(l.last!=h->hp)l.change("队列至目标，来源未解析",l.last,h->hp);
    l.math.at("目标接收",h->hp);
    l.line(msg("目标接收 %.9g | 肢体 %.9g | 潜行 %s | 暴击 %s",h->hp,h->limb,
        h->flags&0x800?"是":"否",h->flags&8?"是":"否"));
    float start=hp(a);
    auto r=original<0xe01630,Ptr>(a,h);
    float end=hp(a);
    if(!l.requested)l.line("未观察到该命中的原生 Health 修改请求");
    if(start-end!=l.healthLoss)l.line(msg("匹配写入窗口之外的 HP 变化 %+.9g（来源未知）",end-start+l.healthLoss));
    l.line(msg("目标处理窗口 HP %.9g → %.9g | 净减少 %.9g",start,end,start-end));
    l.finish(start,end);
    if(l.locationName.empty())l.locationName=h->flags&0x100000?"爆炸":h->part==0xffffffff?"未指定部位":msg("部位 %u",h->part);
    l.summary=msg("%s | %s%s%s | 窗口 HP 变化 %+.9g",l.lines.front().c_str(),l.locationName.c_str(),
        h->flags&0x800?" 潜行":"",h->flags&8?" 暴击":"",end-start);
    emit(std::move(l));return r;
}
// These observers also run in prediction and NPC paths. Associate inner
// calls only with the invocation whose HitData is being recorded.
template<class T> struct Binding {
    T& slot;
    T prior;
    Binding(T& slot,T next):slot(slot),prior(std::exchange(slot,next)){}
    ~Binding(){slot=prior;}
};
thread_local Log* checkingCrit=nullptr;
thread_local Log* adjusting=nullptr;
float roll(){
    float r=original<0x1b12ec0,float>();
    if(checkingCrit&&checkingCrit==active){
        if(active->chanceKnown)
            active->line(msg("暴击随机判定 | %.9g%% × 0.01 与随机值 %.9g 比较（大于等于触发）",active->chance,r));
        else active->line(msg("暴击随机值 %.9g | 几率来源未解析",r));
    }
    return r;
}
float crit(Hit* h){
    Binding<Log*> guard(checkingCrit,active&&active->hit==h?active:nullptr);
    const float input=h->hp;
    auto r=original<0xfc1b00,float>(h);
    if(checkingCrit){
        active->math.at("暴击前输入",input);
        active->gotCrit=true;
        active->extraHP=active->extraPhysical=r;
        if(h->vats)active->line(msg("VATS 暴击标志 %u",unsigned((field<unsigned char>(h->vats,0x122)>>1)&1)));
        active->line(msg("最终暴击标志 %s | 输入 %.9g | 倍率 %.9g | 基础追加 %+.9g",
            h->flags&8?"是":"否",input,h->crit,r));
    }
    return r;
}
float distance(void* p,Ref* a){
    auto l=active&&active->path==0xfbea70&&active->target==a?active:nullptr;
    if(l){
        l->projectileCount=countProjectiles(l->hit);
        l->gotCount=true;
        float factor=field<float>(p,0x218);
        l->line(msg("弹道系数取非负值 %.9g | 命中计算弹体数 %u",factor>=0?factor:0,l->projectileCount));
    }
    auto r=original<0xfce320,float>(p,a);
    if(l)l->line(msg("弹道目标修正 ×%.9g",r));return r;
}
Ptr applyTypes(Hit* h,void* inst,float scale){
    auto l=active&&active->hit==h?active:nullptr;
    float initial=l?h->hp:0;
    if(l){
        l->math.at("类型合并前",initial);
        l->line(msg("附加类型输入缩放 ×%.9g",scale));
    }
    auto r=original<0xfbff70,Ptr>(h,inst,scale);
    if(l){
        l->step("合并类型后",h);
        // FBEC2E, FBE6FC and FBEFEA use the pre-merge HP for both lanes.
        if(l->gotCrit&&(h->hp!=initial||h->physical!=initial)){
            auto accumulate=[&](const char* lane,float merged,float& extra){
                float delta=merged-initial;
                float total=extra+delta*(h->crit-1.f);
                l->line(msg("  %s暴击追加复算 %.9g + (%.9g − %.9g) × (%.9g − 1) = %.9g",
                    lane,extra,merged,initial,h->crit,total));
                extra=total;
            };
            accumulate("生命",h->hp,l->extraHP);
            accumulate("物理",h->physical,l->extraPhysical);
        }
    }
    return r;
}
int typed(void* ctx,TESForm* type,U value){
    auto h=field<Hit*>(ctx,0x10);
    auto l=active&&active->hit==h?active:nullptr;
    float old=l?h->hp:0,oldRes=l?h->typedRemoved:0,oldPhys=l?h->physical:0;
    if(l)l->line(msg("类型 %s | 输入 %u",label(type).c_str(),value));
    auto r=original<0xfc2110,int>(ctx,type,value);
    if(l){
        l->line(msg("  类型抵消 %.9g | 生命列 %+.9g | 其中物理列 %+.9g",h->typedRemoved-oldRes,h->hp-old,h->physical-oldPhys));
        if(type&&type->formType==kFormType_DMGT){
            auto effect=field<TESForm*>(type,0x28);
            if(effect)l->line("  类型关联效果（仅配置，未确认触发） "+label(effect));
        }
    }
    return r;
}
struct ResistCall {Log* log;AV* av;float armor;bool selected=false;bool exponent=false;};
thread_local ResistCall* resisting=nullptr;
float power(float ratio,float exponent){
    auto r=original<0x2936d92,float>(ratio,exponent);
    if(resisting&&resisting->log==active&&active){
        resisting->exponent=true;
        active->line(msg("  抗性幂运算 %.9g ^ %.9g → %.9g（限幅前）",ratio,exponent,r));
    }
    return r;
}
bool curve(AV* av,float* params){
    auto r=original<0x662210,bool>(av,params);
    if(active&&resisting&&resisting->log==active&&resisting->av==av&&r){
        resisting->selected=true;
        if(resisting->armor<=0)return r;
        active->line(msg("  抗性曲线 ((伤害×%.9g%+.9g)/(抗性×%.9g%+.9g))^%.9g",
            params[0],params[1],params[2],params[3],params[4]));
        active->line(msg("  曲线下限 %.9g | 上限 %.9g（正抗性分支）",params[5],params[6]));
    }
    return r;
}
float resistance(AV* av,float value,float armor){
    ResistCall call{active,av,armor};
    Binding<ResistCall*> guard(resisting,&call);
    if(active)active->line(msg("  %s 抗性 %.9g | 输入 %.9g",label((TESForm*)av).c_str(),armor,value));
    auto r=original<0x65fbe0,float>(av,value,armor);
    if(active){
        const char* phase=call.exponent?"幂运算后":call.selected&&armor<=0?"非正抗性":"未观察到幂运算";
        active->line(msg("  %s | 实际保留系数 ×%.9g",phase,r));
    }
    return r;
}
bool afterSneak(Ref* target){
    if(adjusting&&adjusting==active&&active->sneakEntered){
        auto h=active->hit;
        active->change("潜行乘算 · 生命",active->last,h->hp);
        active->math.multiply("潜行",h->sneak,h->hp);
        active->change("潜行乘算 · 物理",active->lastPhysical,h->physical);
    }
    return original<0xe03e20,bool>(target);
}
Ptr regular(Hit* h){
    Binding<Log*> guard(adjusting,active&&active->hit==h?active:nullptr);
    auto r=original<0xfc1290,Ptr>(h);
    if(active&&active->hit==h){
        if(h->vats)active->line(msg("VATS 指令倍率 ×%.9g",field<float>(h->vats,0x118)));
        active->line(msg("潜行 ×%.9g | 生命伤害加成字段 %.9g",h->sneak,h->bonus));
        active->step("常规修正后",h);
    }return r;
}
Ptr limb(Hit* h,void* p){
    if(active&&active->hit==h){
        const bool action=active->path==0xfbe300&&h->weapon&&h->attack;
        float multiplier=action?field<float>(h->attack,0x18):1.f;
        if(action)active->line(msg("近战动作倍率字段 ×%.9g",multiplier));
        active->addition(h,multiplier);
        active->change(action?"动作和追加合计 · 生命":"合入追加 · 生命",active->last,h->hp);
        active->change(action?"动作和追加合计 · 物理":"合入追加 · 物理",active->lastPhysical,h->physical);
        active->step("追加后",h);
    }
    auto r=original<0xfc0980,Ptr>(h,p);
    if(active&&active->hit==h)active->line(msg("肢体伤害初值 %.9g（单列）",h->limb));
    return r;
}
Ptr reduce(Hit* h,bool b){
    if(active&&active->hit==h){
        if(active->path==0xfbef10)active->addition(h,1.f);
        if(active->last!=h->hp)active->change(active->path==0xfbef10?"爆炸追加合计":"减免前调整",active->last,h->hp);
        active->step("减免前",h);
    }
    auto before=h->hp;
    auto r=original<0xfc00b0,Ptr>(h,b);
    if(active&&active->hit==h){
        active->line(msg("物理抵消 %.9g | 格挡字段 %.9g",h->removed,h->block));
        active->step("减免阶段结束",h);
        float remaining=before-h->removed;
        if(h->hp!=remaining)active->line(msg("  其他减免/修正净差 %+.9g（差值，来源未解析）",h->hp-remaining));
    }return r;
}
void* part(void* parts,U index){
    auto p=original<0x55f600,void*>(parts,index);
    if(active&&p){
        auto name=reinterpret_cast<const BSFixedString*>((const char*)p+8)->c_str();
        active->line("部位表 "+label(static_cast<TESForm*>(parts)));
        active->locationName=name&&*name?Str(name):msg("部位 %u",index);
        active->partFactor=field<float>(p,0x80);
        active->line(msg("部位 %s (%u) | 记录倍率 ×%.9g",name?name:"未命名",index,field<float>(p,0x80)));
    }return p;
}
Ptr location(Hit* h){
    float before=h->hp,limbBefore=h->limb;
    if(active&&active->hit==h){
        if(active->gotCount&&active->projectileCount>1){
            float share=1.f/active->projectileCount;
            active->math.multiply("单弹体分摊",share,before,active->projectileCount);
            active->line(msg("单弹体分摊复算 %.9g × (1 / %u) = %.9g | 实测 %.9g",
                active->last,active->projectileCount,active->last*share,before));
            active->compare("分摊至实测，差异未解析",active->last*share,before);
            active->change("单弹体分摊 · 物理",active->lastPhysical,h->physical);
        }else active->compare("部位处理前调整",active->last,before);
        active->math.at("部位处理前调整",before);
    }
    auto r=original<0xfc2d60,Ptr>(h);
    if(active&&active->hit==h){
        active->change("部位结算 · 生命",before,h->hp);
        active->math.multiply("部位",active->partFactor,h->hp);
        active->change("部位结算 · 肢体",limbBefore,h->limb);
        active->last=h->hp;
        active->lastPhysical=h->physical;
    }
    return r;
}

const char* channel(U e){
    switch(e){
    case 1:return "暴击几率";case 2:return "暴击倍率";case 0x11:return "目标暴击几率";
    case 0x9a:return "枪托暴击几率";case 0x82:return "枪托肢体伤害";
    case 0x12:return "潜行倍率";case 0x23:return "攻击";case 0x24:return "受击";
    case 0x1a:return "枪托攻击";case 0x1c:return "重击";
    case 0x63:return "玩家爆炸";case 0x7c:return "爆炸受击";
    case 0x27:return "格挡比例";case 0x50:return "反射几率";
    case 0x25:return "目标抗性";case 0x2d:return "跳弹";
    case 0x5d:return "类型攻击";case 0x5e:return "类型受击";
    default:return "修正";
    }
}
struct PerkFlow{Log* log;U point;float* out;};
thread_local PerkFlow* flow=nullptr;
// Only the observed scalar entry points are instrumented. Never decode other
// entries as floats. The visitor also handles unrelated nested entry points.
U visit(void* self,void* entry){
    auto f=flow;
    if(!f||!entry||f->log!=active||!field<unsigned char>(self,0x29)||
        *field<float**>(self,0x20)!=f->out)
        return original<0x561220,U>(self,entry);
    auto old=*f->out;
    auto r=original<0x561220,U>(self,entry);
    if(old!=*f->out){
        auto i=perks.find(entry);
        auto source=i==perks.end()?Str("未解析 Perk"):label(i->second);
        f->log->change(msg("  %s · %s",channel(f->point),source.c_str()).c_str(),old,*f->out);
    }return r;
}
template<class... A> Ptr runPerks(U e,Ref* actor,float* v,A... args){
    if(!active||!active->hit)return original<0x560d00,Ptr>(e,actor,args...,v);
    float prev=*v;
    PerkFlow f{active,e,v};
    auto old=std::exchange(flow,&f);
    auto r=original<0x560d00,Ptr>(e,actor,args...,v);
    flow=old;
    if(e==0x12){active->sneakEntered=true;active->step("潜行乘算前",active->hit);}
    if(checkingCrit==active&&(e==1||e==0x11||e==0x9a)){active->chance=*v;active->chanceKnown=true;}
    if(prev!=*v||e==0x12||e==2||e==1){
        const char* lane=v==&active->hit->physical?" · 物理":v==&active->hit->hp?" · 生命":"";
        active->change(msg("%s%s 合计",channel(e),lane).c_str(),prev,*v);
    }
    return r;
}
Ptr perk3(U e,Ref* a,float* v){return runPerks(e,a,v);}
Ptr perk4(U e,Ref* a,void* b,float* v){return runPerks(e,a,v,b);}
Ptr perk5(U e,Ref* a,void* b,void* c,float* v){return runPerks(e,a,v,b,c);}
Ptr perk6(U e,Ref* a,void* b,void* c,void* d,float* v){return runPerks(e,a,v,b,c,d);}
struct DamageFrame {
    Log* log;Ref* actor;Ref* source;
    float input,scaled;
    bool consumed=false,sawDifficulty=false;
};
thread_local DamageFrame* applying=nullptr;
float difficulty(U level,AV* av,bool side){
    auto r=original<0x664c50,float>(level,av,side);
    if(active&&applying&&applying->log==active&&applying->actor==active->target&&av==health()){
        applying->sawDifficulty=true;
        applying->scaled=r*applying->input;
        active->math.multiply("难度",r,applying->scaled);
        active->line(msg("难度档 %u | %s | 生命伤害复算 %.9g × %.9g = %.9g",
            level,side?"玩家承伤":"玩家造成",applying->input,r,applying->scaled));
    }
    return r;
}
bool damage(Ref* a,float amount,Ref* source){
    DamageFrame frame{active,a,source,amount,amount};
    Binding<DamageFrame*> bind(applying,&frame);
    if(active&&active->hit&&active->target==a){
        if(active->hit->hp!=amount)active->change("目标接收后未解析变化",active->hit->hp,amount);
        active->line(msg("进入生命伤害处理 %.9g",amount));
        active->math.at("生命处理",amount);
    }
    return original<0xd79eb0,bool>(a,amount,source);
}
struct Write {float* slots;U index;float next;};
struct RequestFrame {Log* log;Ref* actor;Ref* source;AV* av;U slot;float amount;bool observed=false;};
thread_local RequestFrame* pending=nullptr;
// DFAB00 passes the value read before the store and the slot delta after
// the store. A zero delta normally bypasses this call entirely.
struct StoreFrame {
    Log* log;Ref* actor;AV* av;Ref* source;
    float planned,delta=0;
    bool notified=false;
};
thread_local StoreFrame* writing=nullptr;
Ptr notifyStore(Ref* a,AV* av,float oldValue,float delta,Ref* src){
    auto f=writing;
    if(f&&f->log==active&&f->actor==a&&f->av==av&&f->source==src&&!f->notified){
        f->notified=true;
        f->delta=delta;
        active->line(msg("写入后通知 | 写入前 HP %.9g | Health 槽实际变化 %+.9g",oldValue,delta));
        active->compare("槽拟变动至通知，差异未解析",f->planned,delta);
    }
    return original<0xdf7350,Ptr>(a,av,oldValue,delta,src);
}
Ptr writeAV(Ref* a,AV* av,Write* w,Ref* src){
    Binding<StoreFrame*> scope(writing,nullptr);
    if(!active||active->target!=a||av!=health())return original<0xdfa9b0,Ptr>(a,av,w,src);
    const bool matched=pending&&pending->log==active&&pending->actor==a&&
        pending->av==av&&pending->source==src&&pending->slot==w->index&&!pending->observed;
    if(matched)pending->observed=true;
    float before=hp(a),prior=w->slots[w->index],next=w->next;
    active->line(msg("%s | Health 槽 %u | %.9g → 拟写入 %.9g",
        matched?"本次请求匹配":"额外写入，归属未知",w->index,prior,next));
    if(matched){
        float expected=prior+pending->amount;
        active->compare("原槽值加请求量至拟写入值，调整来源未解析",expected,next);
    }
    StoreFrame store{active,a,av,src,next-prior};
    writing=&store;
    auto r=original<0xdfa9b0,Ptr>(a,av,w,src);
    writing=nullptr;
    float after=hp(a);
    if(!store.notified)active->line("未观察到槽变化通知，拟写入值不作实扣依据");
    else active->compare("通知槽变化至窗口 HP 变化，差异未解析",store.delta,after-before);
    if(matched)active->healthLoss+=before-after;
    active->change(matched?"匹配写入窗口 HP":"额外写入窗口 HP",before,after);
    return r;
}
Ptr applyRequest(Log& log,Ref* a,U slot,AV* av,float amount,Ref* src){
    RequestFrame frame{&log,a,src,av,slot,amount};
    Binding<RequestFrame*> bind(pending,&frame);
    auto r=original<0xdf7140,Ptr>(a,slot,av,amount,src);
    if(!frame.observed)log.line("该请求未观察到匹配的 Health 写入调用，不能据请求量推定掉血");
    return r;
}
Ptr request(Ref* a,U slot,AV* av,float amount,Ref* src){
    if(active&&a==active->target&&applying&&applying->log==active&&
       applying->actor==a&&applying->source==src&&!applying->consumed&&av==health()){
        applying->consumed=true;
        active->requested=true;
        ++active->requests;
        active->math.at("请求调整",-amount);
        if(!applying->sawDifficulty)active->line("未观察到难度系数，以进入生命处理的值对照请求");
        active->compare("伤害取负至实际请求，差异未解析",-applying->scaled,amount);
        active->line(msg("Health 修改请求 %+.9g",amount));
        return applyRequest(*active,a,slot,av,amount,src);
    }
    if(src&&src==*g_player&&av==health()){
        Log l;l.target=a;Scope g(&l);
        float start=hp(a);
        l.line(msg("玩家 → %08X | 独立 Health 请求 %+.9g，未关联原命中",a->formID,amount));
        auto r=applyRequest(l,a,slot,av,amount,src);
        float end=hp(a);
        l.summary=msg("玩家 → %08X | 独立请求 | HP 变化 %+.9g",a->formID,end-start);
        l.finish(start,end);
        emit(std::move(l));return r;
    }
    return original<0xdf7140,Ptr>(a,slot,av,amount,src);
}

// Preserve earlier F4SE plugins' direct call replacements at the same site.
// A relative jump or an unrecognisable instruction cannot be chained as a call.
template<U at,U fn,auto handler> struct Chain;
template<U at,U fn,class R,class... Args,R(*handler)(Args...)>
struct Chain<at,fn,handler> {
    inline static Ptr destination;
    inline static Str note;
    static R invoke(Args... args){
        struct Save {PreviousCall v=prior;~Save(){prior=v;}} save;
        prior={fn,destination,&note};
        return handler(args...);
    }
};
// Attribute the direct destination only. A shared trampoline does not
// establish which mod supplies a calculation behind it.
Str moduleName(Ptr dest){
    HMODULE module=nullptr;
    if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(dest),&module))return "非模块地址，来源未知";
    wchar_t path[32768];
    DWORD n=GetModuleFileNameW(module,path,32768);
    if(!n||n>=32768)return "模块名未知";
    auto slash=wcsrchr(path,L'\\');
    auto name=slash?slash+1:path;
    int len=WideCharToMultiByte(CP_UTF8,0,name,-1,nullptr,0,nullptr,nullptr);
    if(len<=1)return "模块名未知";
    Str result(len,'\0');
    WideCharToMultiByte(CP_UTF8,0,name,-1,result.data(),len,nullptr,nullptr);
    result.resize(len-1);
    return result;
}
struct Site {U address,expected;Ptr handler,chain;Ptr* destination;Str* note;};
#define CALL(at,fn,...) {at,fn,(Ptr)&__VA_ARGS__,(Ptr)&Chain<at,fn,&__VA_ARGS__>::invoke,&Chain<at,fn,&__VA_ARGS__>::destination,&Chain<at,fn,&__VA_ARGS__>::note}
Site sites[]={
    CALL(0x3591d2,0x355ed0,applyAttachments),CALL(0x356490,0x354300,applyProperty),
    CALL(0x358e99,0x349070,releaseInstance),
    CALL(0xfc1c2f,0x1b12ec0,roll),CALL(0xfc1c1d,0x560d00,perk4),
    CALL(0xfc164a,0xe03e20,afterSneak),CALL(0xfc11d3,0x560d00,perk5),
    CALL(0x65fc76,0x2936d92,power),
    CALL(0xfa4d8a,0xfd33f0,launch),CALL(0xfc9dc8,0xfd33f0,launch),
    CALL(0xfc9f0a,0xfcc010,retire),CALL(0xfd355a,0x65f030,projectileDamage),
    CALL(0x65f147,0x34d070,weaponAmmo),CALL(0x65f114,0x65ef90,skill),
    CALL(0xe05c31,0xfbea70,build<0xfbea70>),CALL(0xfcceca,0xfbea70,build<0xfbea70>),
    CALL(0xe05c7c,0xfbe300,build<0xfbe300,U,bool>),CALL(0xfccfc9,0xfbe300,build<0xfbe300,U,bool>),
    CALL(0xfbeea1,0xfbef10,build<0xfbef10,void*,float,float>),
    CALL(0xfadf1f,0xfbdef0,releaseBuilt),CALL(0xfcd001,0xfbdef0,releaseBuilt),
    CALL(0xd58f2b,0xfbde80,copyHit),CALL(0xd60d61,0xe01630,process),
    CALL(0xd60d6e,0xfbdef0,releaseQueued),CALL(0xe0603f,0xfbdef0,releaseBuilt),
    CALL(0xfccee8,0xfbdef0,releaseBuilt),
    CALL(0xfbebbd,0xfce320,distance),
    CALL(0xfbebe4,0xfc1b00,crit),CALL(0xfbe6a1,0xfc1b00,crit),CALL(0xfbefa7,0xfc1b00,crit),
    CALL(0xfbec0b,0xfbff70,applyTypes),CALL(0xfbe6dc,0xfbff70,applyTypes),CALL(0xfbefcf,0xfbff70,applyTypes),
    CALL(0xfc003c,0xfc2110,typed),
    CALL(0xfbe699,0x560d00,perk4),CALL(0xfbe829,0x560d00,perk4),CALL(0xfbe8e7,0x560d00,perk5),
    CALL(0xfc2351,0x560d00,perk5),CALL(0x65fc38,0x662210,curve),
    CALL(0xfbf064,0x560d00,perk4),CALL(0xfbf074,0x560d00,perk3),
    CALL(0xfc061b,0x560d00,perk3),CALL(0xfc07aa,0x560d00,perk5),
    CALL(0xfc21da,0x65fbe0,resistance),CALL(0xfc0229,0x65fbe0,resistance),
    CALL(0xfbec55,0xfc1290,regular),CALL(0xfbe8ef,0xfc1290,regular),CALL(0xfbf07c,0xfc1290,regular),
    CALL(0xfbeca2,0xfc0980,limb),CALL(0xfbe967,0xfc0980,limb),
    CALL(0xfbecb8,0xfc00b0,reduce),CALL(0xfbe971,0xfc00b0,reduce),CALL(0xfbf0a2,0xfc00b0,reduce),
    CALL(0xfc2db9,0x55f600,part),CALL(0xfbed41,0xfc2d60,location),CALL(0xfbe979,0xfc2d60,location),
    CALL(0xfc1bcf,0x560d00,perk5),CALL(0xfc1beb,0x560d00,perk5),CALL(0xfc1d14,0x560d00,perk5),
    CALL(0xfc1388,0x560d00,perk5),CALL(0xfc13a9,0x560d00,perk5),CALL(0xfc13db,0x560d00,perk5),
    CALL(0xfc13fc,0x560d00,perk5),CALL(0xfc1424,0x560d00,perk5),CALL(0xfc1445,0x560d00,perk5),
    CALL(0xfc15f4,0x560d00,perk5),CALL(0xfc020a,0x560d00,perk5),
    CALL(0xfc22e5,0x560d00,perk6),CALL(0xfc2319,0x560d00,perk6),
    CALL(0xe018f0,0xd79eb0,damage),CALL(0xd79f6b,0x664c50,difficulty),
    CALL(0xd7a012,0xdf7140,request),CALL(0xdf724b,0xdfa9b0,writeAV),
    CALL(0xdfab00,0xdf7350,notifyStore)
};
#undef CALL
void message(F4SEMessagingInterface::Message* m){
    if(m->type==F4SEMessagingInterface::kMessage_GameDataReady){
        perks.clear();
        if(m->data){
            auto& list=(*g_dataHandler)->arrPERK;
            for(U i=0;i<list.count;i++){
                auto p=list.entries[i];if(!p)continue;
                for(U j=0;j<p->perkEntries.count;j++)perks[p->perkEntries.entries[j]]=p;
            }
        }
    }
    if(m->type==F4SEMessagingInterface::kMessage_PreLoadGame||m->type==F4SEMessagingInterface::kMessage_NewGame){
        ++session;
        {std::lock_guard<std::mutex> clear(assemblyLock);assemblies.clear();}
        std::lock_guard<std::mutex> lock(queueLock);queued.clear();built.clear();launches.clear();
    }
}
bool error(const char* reason,U address){
    auto s=msg("DamageConsole: %s RVA %08X (Win32 %lu)\n",reason,address,GetLastError());
    OutputDebugStringA(s.c_str());
    FILE* f=fopen("DamageConsole-error.log","a");
    if(f){fputs(s.c_str(),f);fclose(f);}
    return false;
}
// Acquire every page before installation so an allocation/protection failure
// cannot leave calls pointing into an unloaded module.
struct Pages {
    std::unordered_map<Ptr,DWORD> old;
    bool acquire(Ptr first,size_t count){
        for(Ptr page=first&~Ptr(4095);page<first+count;page+=4096){
            if(old.count(page))continue;
            DWORD mode;
            if(!VirtualProtect((void*)page,4096,PAGE_EXECUTE_READWRITE,&mode))return false;
            old[page]=mode;
        }
        return true;
    }
    ~Pages(){
        for(auto& p:old){
            DWORD mode;
            if(!VirtualProtect((void*)p.first,4096,p.second,&mode))error("restoring page permissions",U(p.first-base));
            if(!FlushInstructionCache(GetCurrentProcess(),(void*)p.first,4096))error("instruction cache",U(p.first-base));
        }
    }
};
bool install(const F4SEInterface* api){
    auto pool=(F4SETrampolineInterface*)api->QueryInterface(kInterface_Trampoline);
    auto bus=(F4SEMessagingInterface*)api->QueryInterface(kInterface_Messaging);
    tasks=(F4SETaskInterface*)api->QueryInterface(kInterface_Task);
    auto pap=(F4SEPapyrusInterface*)api->QueryInterface(kInterface_Papyrus);
    if(!pool||!tasks||!bus||!pap)return error("missing F4SE interface",0);
    constexpr U visitorSlot=0x560e61+0x27531ef;
    if(*(Ptr*)(base+visitorSlot)!=base+0x561220)return error("perk visitor conflict",visitorSlot);
    for(auto& s:sites){
        auto src=(unsigned char*)(base+s.address);
        if(src[0]!=0xe8)return error("incompatible instruction at call",s.address);
        *s.destination=base+s.address+5+field<int32_t>(src,1);
        if(*s.destination!=base+s.expected){
            s.handler=s.chain;
            *s.note=msg("调用 %08X 已转交 %s（仅直接去向）",s.address,moduleName(*s.destination).c_str());
        }
    }
    auto id=api->GetPluginHandle();
    // Pool belongs to F4SE. Each stub tail-jumps without changing any argument.
    constexpr size_t bytes=sizeof(sites)/sizeof(Site)*14;
    auto mem=(unsigned char*)pool->AllocateFromBranchPool(id,bytes);
    if(!mem)return error("branch pool allocation",0);
    auto pos=mem;
    for(auto& s:sites){
        auto delta=pos-(unsigned char*)(base+s.address+5);
        if(delta<INT32_MIN||delta>INT32_MAX)return error("stub out of range",s.address);
        memcpy(pos,"\xff\x25\0\0\0\0",6);memcpy(pos+6,&s.handler,8);pos+=14;
    }
    if(!FlushInstructionCache(GetCurrentProcess(),mem,bytes))return error("stub flush",0);
    Pages pages;
    if(!pages.acquire(base+visitorSlot,8))return error("visitor page",visitorSlot);
    for(auto& s:sites)if(!pages.acquire(base+s.address+1,4))return error("call page",s.address);
    output::timer=CreateThreadpoolTimer(output::wake,nullptr,nullptr);
    if(!output::timer)return error("console timer creation",0);
    if(!bus->RegisterListener(id,"F4SE",message)){
        CloseThreadpoolTimer(output::timer);
        return error("message registration",0);
    }
    if(!pap->Register(bindHistory)){
        CloseThreadpoolTimer(output::timer);
        return error("Papyrus history registration",0);
    }
    Ptr handler=(Ptr)&visit;
    memcpy((void*)(base+visitorSlot),&handler,sizeof handler);
    pos=mem;
    for(auto& s:sites){
        int32_t delta=(int32_t)(pos-(unsigned char*)(base+s.address+5));
        memcpy((void*)(base+s.address+1),&delta,4);
        pos+=14;
    }
    return true;
}
}
extern "C" __declspec(dllexport) bool F4SEPlugin_Query(const F4SEInterface* api,PluginInfo* info){
    info->infoVersion=PluginInfo::kInfoVersion;info->name="DamageConsole";info->version=9;
    return !api->isEditor&&api->runtimeVersion==RUNTIME_VERSION_1_10_163;
}
extern "C" __declspec(dllexport) bool F4SEPlugin_Load(const F4SEInterface* api){return dc::install(api);}

