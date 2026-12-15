#include <F4SE/Impl/PCH.h>
#include <F4SE/API.h>
#include <F4SE/Interfaces.h>
#include <F4SE/Version.h>
#include "VMBridge.h"

// These gameplay layouts are specific to the classic executable.
static bool supported(const F4SE::QueryInterface* api)
{
    return api && !api->IsEditor() && api->RuntimeVersion() == F4SE::RUNTIME_1_10_163;
}

extern "C" __declspec(dllexport) bool F4SEPlugin_Query(const F4SE::QueryInterface* api, F4SE::PluginInfo* info)
{
    *info = { F4SE::PluginInfo::kVersion, "DamageConsole", 9 };
    return supported(api);
}

bool StartPlugin();

extern "C" __declspec(dllexport) bool F4SEPlugin_Load(const F4SE::LoadInterface* api)
{
    if (!supported(api)) return false;
    F4SE::Init(api, F4SE::InitInfo{ .log = false, .hook = false });
    return StartPlugin();
}


std::uintptr_t ExecutableBase()
{
    return REX::FModule::GetExecutingModule().GetBaseAddress();
}

void QueueTask(std::function<void()> task)
{
    F4SE::GetTaskInterface()->AddTask(std::move(task));
}

// OG's SDK calls this same VM pointer VirtualMachine. Keep its typed
// NativeFunction bindings and latent result ownership on the SDK side.
static bool RegisterVM(RE::BSScript::IVirtualMachine* vm)
{
    return BindFunctions(reinterpret_cast<VirtualMachine*>(vm));
}

void* BranchMemory(std::size_t bytes)
{
    return F4SE::GetTrampolineInterface()->AllocateFromBranchPool(bytes);
}

bool RegisterMessages()
{
    using Bus = F4SE::MessagingInterface;
    return F4SE::GetMessagingInterface()->RegisterListener([](Bus::Message* event) {
        if (event->type == Bus::kGameDataReady) dc::gameData(event->data != nullptr);
        if (event->type == Bus::kPreLoadGame || event->type == Bus::kNewGame) dc::resetSession();
    });
}

bool RegisterHistory() { return F4SE::GetPapyrusInterface()->Register(RegisterVM); }

bool StartPlugin()
{
    return F4SE::GetTaskInterface() && F4SE::GetMessagingInterface() &&
        F4SE::GetPapyrusInterface() && F4SE::GetTrampolineInterface() && dc::install();
}
