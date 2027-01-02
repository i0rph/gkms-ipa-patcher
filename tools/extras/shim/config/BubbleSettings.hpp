#pragma once

#include <atomic>

namespace GakumasLocal::Config {
    // Keep scene preferences independent of the master switch. Missing keys
    // in profiles created before these controls were added default to on.
    inline std::atomic_bool bubbleSubtitles{true}, bubbleHome{true}, bubbleDearness{true},
        bubbleCostume{true}, bubbleSchedule{true}, bubbleLogin{true};

    struct BubbleOption {
        const char* key;
        std::atomic_bool& value;
    };
    inline const BubbleOption bubbleOptions[] = {
        {"bubbleSubtitles", bubbleSubtitles},
        {"bubbleHome", bubbleHome},
        {"bubbleDearness", bubbleDearness},
        {"bubbleCostume", bubbleCostume},
        {"bubbleSchedule", bubbleSchedule},
        {"bubbleLogin", bubbleLogin},
    };

    template<class Json>
    inline void LoadBubbleSettings(const Json& config) {
        for (const auto& option : bubbleOptions)
            option.value.store(config.value(option.key, true));
    }
}
