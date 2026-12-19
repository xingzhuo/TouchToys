#pragma once
#include <vector>
namespace touchtoys::app {
// Only at a quiescent generation boundary, after consumers have stopped.
template<class T> void ReleaseStorage(std::vector<T>& items)noexcept{
    std::vector<T>().swap(items);
}
}