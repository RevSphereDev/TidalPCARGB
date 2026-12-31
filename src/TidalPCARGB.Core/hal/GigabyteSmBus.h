#pragma once
#include "hal/GigabyteBios.h"
#include "hal/SmBus.h"

#include <memory>
#include <string>

namespace tidal {

// SMBus of a Gigabyte motherboard, through its BIOS. Uses only the five functions that transfer data over the
// SMBus, and the allow-list of SmBus applies to them like everywhere else.
class GigabyteSmBus final : public SmBus {
public:
    // Only for boards that FindGigabyteBoard knows. Needs administrator rights. Returns null and fills `error`
    // on failure.
    static std::unique_ptr<GigabyteSmBus> Open(std::string& error);

    // `mutex` is the lock that hardware tools share.
    GigabyteSmBus(std::unique_ptr<BiosFunctions> bios, UniqueHandle mutex);

protected:
    bool Acquire() override;
    void Release() override;
    bool Execute(Transfer& transfer) override;

private:
    std::unique_ptr<BiosFunctions> bios_;
    UniqueHandle mutex_;
};

} // namespace tidal
