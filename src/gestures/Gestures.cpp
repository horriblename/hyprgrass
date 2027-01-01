#include "Gestures.hpp"
#include "Actions.hpp"
#include "CompletedGesture.hpp"
#include "DragGesture.hpp"
#include "Shared.hpp"
#include <memory>
#include <optional>
#include <utility>
#include <wayfire/touch/touch.hpp>

void IGestureManager::updateGestures(const wf::touch::gesture_event_t& ev) {
    if (m_sGestureState.fingers.size() == 1 && ev.type == wf::touch::EVENT_TYPE_TOUCH_DOWN) {
        this->inhibitTouchEvents       = false;
        this->activeDragGesture        = std::nullopt;
        this->promisedCompletedGesture = std::nullopt;
        this->cachedFoundGestures      = std::nullopt;
    }
    bool should_reset      = m_sGestureState.fingers.size() == 1 && ev.type == wf::touch::EVENT_TYPE_TOUCH_DOWN;
    this->gestureTriggered = false;
    for (const auto& gesture : m_vGestures) {
        if (should_reset) {
            gesture->reset(ev.time);
        }

        if (!this->gestureTriggered) {
            gesture->update_state(ev);
        }
    }
}

void IGestureManager::cancelTouchEventsOnAllWindows() {
    if (!this->inhibitTouchEvents) {
        this->inhibitTouchEvents = true;
        this->sendCancelEventsToWindows();
    }
}

FoundGestures IGestureManager::findGestureBindOnce(const std::string& bind) {
    if (!this->cachedFoundGestures) {
        this->cachedFoundGestures = this->findGestureBind(bind);
    }

    return *this->cachedFoundGestures;
}

FindGestureResult IGestureManager::reserveCompletedGesture(const CompletedGestureEvent& gev) {
    if (this->gestureTriggered) {
        return FindGestureResult::NONE;
    }

    // there is already a found gesture (from another gesture event)
    if (this->promisedCompletedGesture) {
        return FindGestureResult::NONE;
    }

    const auto found = this->findGestureBindOnce(gev.to_string());
    if (found.status != FindGestureResult::NONE) {
        this->promisedCompletedGesture = gev;
    }

    return found.status;
}

FindGestureResult IGestureManager::emitCompletedGesture(const CompletedGestureEvent& gev) {
    if (this->gestureTriggered) {
        return FindGestureResult::NONE;
    }

    if (this->promisedCompletedGesture && gev != this->promisedCompletedGesture.value()) {
        return FindGestureResult::NONE;
    }

    const auto found = this->findGestureBindOnce(gev.to_string());
    if (found.status == FindGestureResult::NONE) {
        return FindGestureResult::NONE;
    }

    auto result = this->handleCompletedGesture(gev, found);
    if (result != FindGestureResult::NONE) {
        this->gestureTriggered = true;
        this->stopLongPressTimer();
    }

    return result;
}

bool IGestureManager::emitDragGesture(const DragGestureEvent& gev) {
    if (this->gestureTriggered) {
        return false;
    }

    // there is already a found gesture (from another gesture event)
    if (this->promisedCompletedGesture) {
        return false;
    }

    const auto found = this->findGestureBindOnce(gev.to_string());
    bool handled     = this->handleDragGesture(gev, found);
    if (handled) {
        this->gestureTriggered  = true;
        this->activeDragGesture = std::optional(gev);
        this->stopLongPressTimer();
    }

    return handled;
}

bool IGestureManager::emitDragGestureEnd(const DragGestureEvent& gev) {
    if (this->activeDragGesture.has_value() && this->activeDragGesture->type == gev.type) {

        const auto found = this->findGestureBindOnce(gev.to_string());
        this->handleDragGestureEnd(gev, found);
        this->activeDragGesture = std::nullopt;
        return true;
    }
    return false;
}

// @return whether or not to inhibit further actions
bool IGestureManager::onTouchDown(const wf::touch::gesture_event_t& ev) {
    // NOTE @m_sGestureState is used in gesture-completed callbacks
    // during touch down and motion it must be updated before updating the
    // gestures, so that the callbacks see the event that completed them
    // in touch up it must be updated AFTER updating the gestures
    this->m_sGestureState.update(ev);
    this->updateGestures(ev);

    if (this->activeDragGesture.has_value()) {
        this->dragGestureUpdate(ev);
    }

    return this->eventForwardingInhibited();
}

bool IGestureManager::onTouchUp(const wf::touch::gesture_event_t& ev) {
    this->updateGestures(ev);
    this->m_sGestureState.update(ev);

    if (this->activeDragGesture.has_value()) {
        this->dragGestureUpdate(ev);
    }

    return this->eventForwardingInhibited();
}

bool IGestureManager::onTouchMove(const wf::touch::gesture_event_t& ev) {
    this->m_sGestureState.update(ev);
    this->updateGestures(ev);

    if (this->activeDragGesture.has_value()) {
        this->dragGestureUpdate(ev);
    }

    return this->eventForwardingInhibited();
}

GestureDirection IGestureManager::find_swipe_edges(wf::touch::point_t point, int edge_margin) {
    auto mon = this->getMonitorArea();

    GestureDirection edge_directions = 0;

    if (point.x <= mon.x + edge_margin) {
        edge_directions |= GESTURE_DIRECTION_LEFT;
    }

    if (point.x >= mon.x + mon.w - edge_margin) {
        edge_directions |= GESTURE_DIRECTION_RIGHT;
    }

    if (point.y <= mon.y + edge_margin) {
        edge_directions |= GESTURE_DIRECTION_UP;
    }

    if (point.y >= mon.y + mon.h - edge_margin) {
        edge_directions |= GESTURE_DIRECTION_DOWN;
    }

    return edge_directions;
}

void IGestureManager::addTouchGesture(std::unique_ptr<wf::touch::gesture_t> gesture) {
    this->m_vGestures.emplace_back(std::move(gesture));
}

void IGestureManager::addMultiFingerGesture(
    double base_threshold, double base_finger_slip, const float* sensitivity, const int64_t* timeout
) {
    auto swipe = std::make_unique<CMultiAction>(base_threshold, base_finger_slip, sensitivity, timeout);

    auto swipe_ptr = swipe.get();

    auto swipe_and_emit =
        std::make_unique<OnCompleteAction>(std::move(swipe), [=, this](uint32_t time, bool cancelled) {
            if (cancelled || this->activeDragGesture.has_value()) {
                return;
            }

            const auto gesture = DragGestureEvent{
                .time         = time,
                .type         = GestureType::SWIPE,
                .direction    = swipe_ptr->target_direction,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size())
            };
            const auto completed = CompletedGestureEvent{
                .type         = GestureType::SWIPE,
                .direction    = swipe_ptr->target_direction,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size())
            };

            FindGestureResult handled = this->reserveCompletedGesture(completed);
            if (handled != FindGestureResult::NONE) {
                if (handled == FindGestureResult::FOUND)
                    this->cancelTouchEventsOnAllWindows();
                return;
            }

            if (this->emitDragGesture(gesture)) {
                this->cancelTouchEventsOnAllWindows();
            }
        });

    auto swipe_liftoff = std::make_unique<LiftoffAction>();
    auto liftoff_and_ack =
        std::make_unique<OnCompleteAction>(std::move(swipe_liftoff), [=, this](uint32_t time, bool _) {
            const auto drag = DragGestureEvent{
                .time         = time,
                .type         = GestureType::SWIPE,
                .direction    = 0,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size())
            };
            if (this->emitDragGestureEnd(drag)) {
                return;
            }

            const auto gesture = CompletedGestureEvent{
                .type         = GestureType::SWIPE,
                .direction    = swipe_ptr->target_direction,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size()),
            };

            // cancel event already sent to windows on 3 finger down
            this->emitCompletedGesture(gesture);
        });

    std::vector<std::unique_ptr<wf::touch::gesture_action_t>> swipe_actions;
    swipe_actions.emplace_back(std::move(swipe_and_emit));
    swipe_actions.emplace_back(std::move(liftoff_and_ack));

    auto cancel = [this]() { this->handleCancelledGesture(); };

    this->addTouchGesture(std::make_unique<wf::touch::gesture_t>(std::move(swipe_actions), []() {}, cancel));
}

void IGestureManager::addMultiFingerTap(double base_finger_slip, const float* sensitivity, const int64_t* timeout) {
    auto tap = std::make_unique<MultiFingerTap>(base_finger_slip, sensitivity, timeout);

    std::vector<std::unique_ptr<wf::touch::gesture_action_t>> tap_actions;
    tap_actions.emplace_back(std::move(tap));

    auto ack = [this]() {
        const auto gesture = CompletedGestureEvent{
            .type         = GestureType::TAP,
            .direction    = 0,
            .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size()),
        };
        if (this->emitCompletedGesture(gesture) == FindGestureResult::FOUND) {
            this->cancelTouchEventsOnAllWindows();
        }
    };
    auto cancel = [this]() { this->handleCancelledGesture(); };

    this->addTouchGesture(std::make_unique<wf::touch::gesture_t>(std::move(tap_actions), ack, cancel));
}

void IGestureManager::addLongPress(double base_finger_slip, const float* sensitivity, const int64_t* delay) {
    auto long_press_and_emit = std::make_unique<OnCompleteAction>(
        std::make_unique<LongPress>(
            base_finger_slip, sensitivity, delay,
            [this](uint32_t current_time, uint32_t delay) { this->updateLongPressTimer(current_time, delay); }
        ),
        [this](uint32_t time, bool cancelled) {
            if (cancelled || this->activeDragGesture.has_value()) {
                return;
            }

            const auto gesture1 = CompletedGestureEvent{
                .type         = GestureType::LONG_PRESS,
                .direction    = 0,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size()),
            };

            FindGestureResult handled = this->emitCompletedGesture(gesture1);
            if (handled != FindGestureResult::NONE) {
                if (handled == FindGestureResult::FOUND)
                    this->cancelTouchEventsOnAllWindows();
                return;
            }

            const auto gesture = DragGestureEvent{
                .time         = time,
                .type         = GestureType::LONG_PRESS,
                .direction    = 0,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size())
            };

            if (this->emitDragGesture(gesture)) {
                this->cancelTouchEventsOnAllWindows();
            }
        }
    );

    auto lift_all_and_ack =
        std::make_unique<OnCompleteAction>(std::make_unique<LiftAll>(), [this](uint32_t time, bool _) {
            if (this->activeDragGesture.has_value()) {
                DragGestureEvent gev = {this->activeDragGesture.value()};
                gev.time             = time;
                this->emitDragGestureEnd(gev);
                return;
            };
        });

    std::vector<std::unique_ptr<wf::touch::gesture_action_t>> long_press_actions;
    long_press_actions.emplace_back(std::move(long_press_and_emit));
    long_press_actions.emplace_back(std::move(lift_all_and_ack));

    auto cancel = [this]() {
        this->stopLongPressTimer();
        this->handleCancelledGesture();
    };

    this->addTouchGesture(std::make_unique<wf::touch::gesture_t>(std::move(long_press_actions), []() {}, cancel));
}

void IGestureManager::addEdgeSwipeGesture(
    double base_threshold, double base_finger_slip, const float* sensitivity, const int64_t* timeout,
    const long int* edge_margin
) {
    auto edge     = std::make_unique<CMultiAction>(base_threshold, base_finger_slip, sensitivity, timeout);
    auto edge_ptr = edge.get();
    auto edge_drag_begin =
        std::make_unique<OnCompleteAction>(std::move(edge), [=, this](uint32_t time, bool cancelled) {
            if (cancelled || this->activeDragGesture)
                return;

            auto origin_edges = this->find_swipe_edges(m_sGestureState.get_center().origin, *edge_margin);

            if (origin_edges == 0) {
                return;
            }
            auto direction = edge_ptr->target_direction;
            auto gesture   = DragGestureEvent{
                  .time         = time,
                  .type         = GestureType::EDGE_SWIPE,
                  .direction    = direction,
                  .finger_count = static_cast<uint32_t>(edge_ptr->finger_count),
                  .edge_origin  = origin_edges
            };
            auto completed = CompletedGestureEvent{
                .type         = GestureType::EDGE_SWIPE,
                .direction    = direction,
                .finger_count = static_cast<uint32_t>(edge_ptr->finger_count),
                .edge_origin  = origin_edges
            };

            FindGestureResult handled = this->reserveCompletedGesture(completed);
            if (handled != FindGestureResult::NONE) {
                if (handled == FindGestureResult::FOUND)
                    this->cancelTouchEventsOnAllWindows();
                return;
            }

            if (this->emitDragGesture(gesture)) {
                this->cancelTouchEventsOnAllWindows();
            }
        });
    auto release_and_ack = std::make_unique<OnCompleteAction>(
        std::make_unique<wf::touch::touch_action_t>(1, false), [edge_ptr, edge_margin, this](uint32_t time, bool _) {
            auto origin_edges = find_swipe_edges(m_sGestureState.get_center().origin, *edge_margin);
            auto direction    = edge_ptr->target_direction;
            auto dragEvent    = DragGestureEvent{
                   .time         = time,
                   .type         = GestureType::EDGE_SWIPE,
                   .direction    = direction,
                   .finger_count = static_cast<uint32_t>(edge_ptr->finger_count),
                   .edge_origin  = origin_edges,
            };

            if (this->emitDragGestureEnd(dragEvent)) {
                return;
            }

            if (origin_edges == 0) {
                return;
            }

            auto event = CompletedGestureEvent{
                .type         = GestureType::EDGE_SWIPE,
                .direction    = direction,
                .finger_count = static_cast<uint32_t>(edge_ptr->finger_count),
                .edge_origin  = origin_edges,
            };

            this->emitCompletedGesture(event);
        }
    );
    // TODO do I really need this:
    // edge->set_move_tolerance(SWIPE_INCORRECT_DRAG_TOLERANCE * *sensitivity);

    // The release action needs longer duration to handle the case where the
    // gesture is actually longer than the max distance.
    // TODO make this adjustable:
    // edge_release->set_duration(GESTURE_BASE_DURATION * 1.5 * *sensitivity);

    std::vector<std::unique_ptr<wf::touch::gesture_action_t>> edge_swipe_actions;
    edge_swipe_actions.emplace_back(std::move(edge_drag_begin));
    edge_swipe_actions.emplace_back(std::move(release_and_ack));

    auto cancel = [this]() { this->handleCancelledGesture(); };

    auto gesture = std::make_unique<wf::touch::gesture_t>(std::move(edge_swipe_actions), []() {}, cancel);
    this->addTouchGesture(std::move(gesture));
}

// TODO: timeouts (also in other gestures)
void IGestureManager::addPinchGesture(double base_threshold, const float* sensitivity, const int64_t* timeout) {
    auto pinch_begin = std::make_unique<PinchAction>(base_threshold, sensitivity);

    auto pinch_wrapper =
        std::make_unique<OnCompleteAction>(std::move(pinch_begin), [this](uint32_t time, bool cancelled) {
            if (cancelled || this->activeDragGesture)
                return;

            GestureDirection dir =
                this->m_sGestureState.get_pinch_scale() < 1.0 ? GESTURE_DIRECTION_OUT : GESTURE_DIRECTION_IN;

            auto completed = CompletedGestureEvent{
                .type         = GestureType::PINCH,
                .direction    = dir,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size()),
            };

            FindGestureResult handled = this->reserveCompletedGesture(completed);
            if (handled != FindGestureResult::NONE) {
                if (handled == FindGestureResult::FOUND)
                    this->cancelTouchEventsOnAllWindows();
                return;
            }

            auto gesture = DragGestureEvent{
                .time         = time,
                .type         = GestureType::PINCH,
                .direction    = dir,
                .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size()),
                .edge_origin  = 0,
            };
            if (this->emitDragGesture(gesture)) {
                this->cancelTouchEventsOnAllWindows();
                return;
            }
        });
    auto release = std::make_unique<LiftoffAction>();

    std::vector<std::unique_ptr<wf::touch::gesture_action_t>> pinch_actions;
    pinch_actions.emplace_back(std::move(pinch_wrapper));
    pinch_actions.emplace_back(std::move(release));

    auto ack = [this]() {
        auto dir   = this->m_sGestureState.get_pinch_scale() < 1.0 ? GESTURE_DIRECTION_OUT : GESTURE_DIRECTION_IN;
        auto event = CompletedGestureEvent{
            .type         = GestureType::PINCH,
            .direction    = dir,
            .finger_count = static_cast<uint32_t>(this->m_sGestureState.fingers.size()),
            .edge_origin  = 0,
        };

        if (this->emitCompletedGesture(event) != FindGestureResult::NONE) {
            return;
        }

        if (this->activeDragGesture.has_value()) {
            auto active = this->activeDragGesture.value();
            if (this->emitDragGestureEnd(active)) {
                return;
            }
        }
    };
    auto cancel = [this]() {
        // e.g. another finger touched down mid-pinch: without this the drag would
        // stay active, with nothing left to end it
        if (this->activeDragGesture.has_value() && this->activeDragGesture->type == GestureType::PINCH) {
            this->emitDragGestureEnd(DragGestureEvent{this->activeDragGesture.value()});
        }
        this->handleCancelledGesture();
    };

    auto gesture = std::make_unique<wf::touch::gesture_t>(std::move(pinch_actions), ack, cancel);
    this->addTouchGesture(std::move(gesture));
}
