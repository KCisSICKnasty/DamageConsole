#pragma once
#include <cstdint>
#include <functional>
#include <memory>
class VirtualMachine;
std::uintptr_t ExecutableBase();
bool BindFunctions(VirtualMachine*);
void QueueTask(std::function<void()> task);

template<class T> void Submit(T* job)
{
    QueueTask([owner = std::shared_ptr<T>(job)] { owner->Run(); });
}

namespace dc {
    bool install();
    void gameData(bool loaded);
    void resetSession();
}
void* BranchMemory(std::size_t bytes);
bool RegisterMessages();
bool RegisterHistory();
