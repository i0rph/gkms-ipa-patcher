#pragma once
// 저장소 코드가 읽는 설정. 값은 Extras.mm이 NSUserDefaults에서 채운다.
#include "BubbleSettings.hpp"
#include <atomic>

namespace GakumasLocal::Config {
    inline std::atomic_bool dbgMode{true}; // 저장소에서는 전체 스위치다. 여기서는 항목마다 따로 켠다.
    inline std::atomic_bool exchangeCardBadges{false}, unlockAllLiveCostume{false}, unlockAllLive{false}, produceBgmPicker{false};
}
