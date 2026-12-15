#pragma once
//
// ⇨ HUI ON A DAW SLOT (ORC DAW Bridge plan, block F, stage 4).
//
// As McuClient (DawMcu.h) does for MCU: what the DAW sends is parsed and kept by
// HuiLayer.h and goes into the Bridge as the lines a socket client sends, so the
// Bridge stays the one place that writes the model. What the Bridge queues for the
// slot goes back to the DAW as HUI.
//
// HUI's own rules: the DAW is there while it pings (90 00 00, answered 90 00 7F)
// and gone 3 s after the last ping; names are 4 characters; no colours; meters
// are stereo; the V-Pot ring is a pan only while the PAN assignment (zone 0B port
// 2) is lit, or no assignment is.

#include "DawClient.h"
#include "DawProfiles.h"   // huiId, huiOfId
#include "HuiLayer.h"

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

namespace orc::daw {

class HuiClient : public DawClient {
  public:
    HuiClient(int slot, std::string daw);

    std::vector<mcu::Bytes> fromDaw(const std::uint8_t* p, std::size_t n, std::int64_t nowMs) override;
    std::vector<mcu::Bytes> tick(std::int64_t nowMs) override;
    void close() override;
    int slot() const override;

  private:
    void attach_();
    void detach_();
    void push_();
    void toHui_(const std::string& line, std::vector<mcu::Bytes>& out);
    bool ringIsPan_() const;

    struct Sent {
        bool        known = false;
        std::string name;
        int         fader = -1;
        int         ring  = -1;
        bool        mute = false, solo = false, sel = false, arm = false;
    };

    mutable std::mutex              mx_;
    const int                       want_;
    const std::string               daw_;
    int                             slot_ = -1;
    mcu::Parser                     parser_;
    hui::Shadow                     sh_;
    std::array<Sent, hui::kStrips>  sent_{};
    std::array<double, hui::kStrips> pan_{};
    std::array<std::array<int, 2>, hui::kStrips> meterSent_{};
    int                             transportSent_ = -1;
    std::array<std::array<int, hui::kPorts>, hui::kZones> lampSent_{};
    std::int64_t                    meterAtMs_ = 0;
};

} // namespace orc::daw
