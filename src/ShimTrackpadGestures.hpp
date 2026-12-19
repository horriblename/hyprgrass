#include "gestures/CompletedGesture.hpp"
#include "gestures/Shared.hpp"
#include <any>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include <hyprland/src/config/ConfigManager.hpp>

#define private public
#include <hyprland/src/input/trackpad/GestureTypes.hpp>
#include <hyprland/src/input/trackpad/TrackpadGestures.hpp>
#undef private

constexpr size_t MOD_MASK_SHIFT = 8;
constexpr size_t FINGERS_MASK   = 0xFF; // lowest 8 bits

GestureDirection toHyprgrassDirection(eTrackpadGestureDirection dir);

struct GesturePattern {
    GestureType type;
    eTrackpadGestureDirection direction;
    size_t fingersOrOrigin;
    // bit mask of eKeyboardModifiers
    uint32_t modMask = 0;

    inline size_t fingers() const {
        return fingersOrOrigin;
    }

    inline GestureDirection edgeOrigin() const {
        return static_cast<GestureDirection>(this->fingersOrOrigin >> MOD_MASK_SHIFT);
    }

    inline uint32_t edgeFingerCount() const {
        return static_cast<uint32_t>(this->fingersOrOrigin & FINGERS_MASK);
    }

    static eTrackpadGestureDirection originFromFingers(size_t);
    std::string to_string() const {
        CompletedGestureEvent gev{
            .type         = this->type,
            .direction    = toHyprgrassDirection(this->direction),
            .finger_count = static_cast<uint32_t>(this->type == GestureType::EDGE_SWIPE ? this->edgeFingerCount() : this->fingers()),
            .edge_origin  = this->type == GestureType::EDGE_SWIPE ? this->edgeOrigin() : 0,
        };
        return gev.to_string();
    }
};

std::expected<GesturePattern, std::string> parseGesturePattern(const std::string_view& s);

struct ShimTrackpadGestures {
  public:
    ShimTrackpadGestures() {
        gestures[0] = Input::Trackpad::CTrackpadGestures();
        gestures[1] = Input::Trackpad::CTrackpadGestures();
        gestures[2] = Input::Trackpad::CTrackpadGestures();
        gestures[3] = Input::Trackpad::CTrackpadGestures();
    }

    inline Input::Trackpad::CTrackpadGestures* swipe() {
        return &gestures[size_t(GestureType::SWIPE)];
    }
    inline Input::Trackpad::CTrackpadGestures* edge() {
        return &gestures[size_t(GestureType::EDGE_SWIPE)];
    }
    inline Input::Trackpad::CTrackpadGestures* longPress() {
        return &gestures[size_t(GestureType::LONG_PRESS)];
    }
    inline Input::Trackpad::CTrackpadGestures* pinch() {
        return &gestures[size_t(GestureType::PINCH)];
    }

    inline Input::Trackpad::CTrackpadGestures* get(GestureType type) {
        if (0 <= size_t(type) && size_t(type) < sizeof(gestures) / sizeof(Input::Trackpad::CTrackpadGestures))
            return &gestures[size_t(type)];

        return nullptr;
    }

    // maybe making a function returning std::array would be better? idk
    Input::Trackpad::CTrackpadGestures gestures[4];

    void listGestures();

    static bool isPinch(eTrackpadGestureDirection dir);
    static bool isSingleDirection(eTrackpadGestureDirection dir);
    static bool isSinglePinchDirection(eTrackpadGestureDirection dir);
};

inline std::unique_ptr<ShimTrackpadGestures> g_pShimTrackpadGestures;
