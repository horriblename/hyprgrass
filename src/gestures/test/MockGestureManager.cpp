#include "MockGestureManager.hpp"
#include <iostream>

#define CONFIG_SENSITIVITY 1.0

void hyprgrass_debug(const std::string& s) {
    std::cout << "[debug] " << s << "\n";
}

FoundGestures CMockGestureManager::findGestureBind(const std::string&) const {
    ++this->findGestureBindCalls;
    return FoundGestures{.status = this->completedEventsResult};
}

static std::ostream& operator<<(std::ostream& out, const CompletedGestureEvent& gev) {
    return out << gev.to_string();
}

static std::ostream& operator<<(std::ostream& out, const DragGestureEvent& gev) {
    return out << gev.to_string();
}

std::ostream& operator<<(std::ostream& out, const GestureEvent& gev) {
    if (std::holds_alternative<CompletedGestureEvent>(gev)) {
        return out << std::get<CompletedGestureEvent>(gev);
    } else {
        return out << std::get<DragGestureEvent>(gev);
    }
}

FindGestureResult
CMockGestureManager::handleCompletedGesture(const CompletedGestureEvent& gev, const FoundGestures& found) {
    std::cout << "gesture triggered: " << gev.to_string() << "\n";
    if (found.status != FindGestureResult::NONE)
        this->triggered = gev;
    return found.status;
}

bool CMockGestureManager::handleDragGesture(const DragGestureEvent& gev, const FoundGestures& found) {
    std::cout << "drag started: " << gev.to_string() << "\n";
    this->dragBeginDelta = this->m_sGestureState.get_center().delta();
    return this->handlesDragEvents;
}

void CMockGestureManager::dragGestureUpdate(const wf::touch::gesture_event_t& gev) {
    std::cout << "drag update" << std::endl;
}

void CMockGestureManager::handleDragGestureEnd(const DragGestureEvent& gev, const FoundGestures& found) {
    std::cout << "drag end: " << gev.to_string() << "\n";
    this->dragEnded = true;
}

void CMockGestureManager::handleCancelledGesture() {
    std::cout << "gesture cancelled\n";
    this->cancelled = true;
}

void CMockGestureManager::sendCancelEventsToWindows() {
    this->sentWindowCancel = true;
    std::cout << "cancel touch on windows\n";
}
