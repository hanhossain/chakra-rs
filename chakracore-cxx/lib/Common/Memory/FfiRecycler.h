#pragma once
namespace Memory {
class Recycler;

class FfiRecycler {
public:
    explicit FfiRecycler(Recycler *recycler);

    void ClearObjectBeforeCollectCallbacks() const;

private:
    Recycler *recycler_;
};
} // namespace Memory
