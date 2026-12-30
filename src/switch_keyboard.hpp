#pragma once

#include <SDL.h>
#include <switch.h>

#include "keyboard_taco.hpp"
#include "keyboard_taco/k380_input.h"

#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class SwitchKeyboard {
public:
    using Clock = std::chrono::steady_clock;

    struct Device {
        u64 address;
        std::string name;
    };

    enum class Activity { idle, connecting, scanning, loadingAddress, pairing };
    enum class Prompt { none, number, legacyPin, confirm, confirmed };

    SwitchKeyboard() = default;
    SwitchKeyboard(const SwitchKeyboard&) = delete;
    SwitchKeyboard& operator=(const SwitchKeyboard&) = delete;
    ~SwitchKeyboard();
    void setForeground(bool foreground);
    void update(bool acceptKeys = true);
    int waitMilliseconds() const;
    SDL_Keymod modifiers() const;

    bool available() const { return input.session != INVALID_HANDLE; }
    bool connected() const { return channelOpen; }
    bool canChangeAddress() const { return addressRefresh; }
    bool connectionCompleted() const { return completed; }
    u64 address() const { return target; }
    Activity activity() const { return operation; }
    Prompt prompt() const { return pairingPrompt; }
    int passkey() const { return pairingCode; }
    const std::string& message() const { return status; }
    const std::vector<Device>& devices() const { return candidates; }

    void reconnect();
    void scanForKeyboards();
    void pair(u64 address);
    void confirm();
    void cancel();
    void suspendKeys();

private:
    Service input{};
    Service scan{};
    Event coreEvent{};
    bool driver = false;
    bool manager = false;
    bool foreground = false;
    bool channelOpen = false;
    bool addressRefresh = false;
    bool completed = false;
    bool automaticConnect = false;
    bool caps = false;
    bool inquiryStarted = false;
    u64 target = 0;
    u64 pendingAddress = 0;
    Activity operation = Activity::idle;
    Prompt pairingPrompt = Prompt::none;
    int pairingCode = 0;
    std::string status;
    std::vector<Device> candidates;
    Clock::time_point deadline{};
    Clock::time_point nextService{};
    Clock::time_point nextStateCheck{};
    Clock::time_point tryHidAt{};
    bool bondWasAbsent = false;
    bool requestedHid = false;

    keyboard_taco::KeyboardState keys{keyboard_taco::Source::BluetoothKeyboard};
    std::vector<keyboard_taco::KeyEvent> transitions;
    std::uint8_t repeatUsage = 0;
    Clock::time_point repeatAt{};

    bool openInput();
    bool openDriver(bool notifications);
    void closeDriver();
    void pollInput(bool acceptKeys, Clock::time_point now);
    void emitKey(const keyboard_taco::KeyEvent& key, bool repeat);
    void pollBluetooth(Clock::time_point now);
    void addDevice(BtdrvAddress address, std::string_view name);
    void readScanResults();
    void finishScan();
    void beginPairing();
    void beginConnection(bool alreadyRequested);
    void fail(std::string message);
    std::optional<bool> isPaired() const;
};
