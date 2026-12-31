#include "switch_keyboard.hpp"

#include "keyboard_taco/k380_address.h"
#include "keyboard_taco/k380_text.h"
#include "setup.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>

using namespace std::chrono_literals;

namespace {
// Atmosphère SM commands and results used by the KeyboardTaco bridge.
constexpr u32 SmHasService = 65100;
constexpr Result SmOutOfSessions = MAKERESULT(21, 3);
constexpr Result SmNotAllowed = MAKERESULT(21, 8);

u64 configuredAddress()
{
    auto* file = std::fopen("sdmc:" K380_ADDRESS_FILE, "rb");
    if (!file) return 0;
    char buffer[K380_ADDRESS_FILE_LIMIT];
    const auto size = std::fread(buffer, 1, sizeof buffer, file);
    const auto address = size < sizeof buffer && !std::ferror(file) ? k380_parse_address(buffer, size) : 0;
    std::fclose(file);
    return address;
}

BtdrvAddress driverAddress(u64 address)
{
    BtdrvAddress result{};
    for (auto i = sizeof result.address; i > 0; --i) {
        result.address[i - 1] = static_cast<u8>(address);
        address >>= 8;
    }
    return result;
}

u64 numericAddress(BtdrvAddress address)
{
    u64 result = 0;
    for (const auto octet : address.address) result = (result << 8) | octet;
    return result;
}

template <std::size_t Size>
std::string_view bluetoothName(const char (&name)[Size])
{
    return {name, static_cast<std::size_t>(std::find(name, name + Size, '\0') - name)};
}

SDL_Keymod keyModifiers(std::uint8_t hid, bool caps)
{
    constexpr SDL_Keymod mapping[]{KMOD_LCTRL, KMOD_LSHIFT, KMOD_LALT, KMOD_LGUI,
                                   KMOD_RCTRL, KMOD_RSHIFT, KMOD_RALT, KMOD_RGUI};
    int modifiers = caps ? KMOD_CAPS : 0;
    for (unsigned bit = 0; bit < SDL_arraysize(mapping); ++bit) {
        if (hid & (1u << bit)) modifiers |= mapping[bit];
    }
    return static_cast<SDL_Keymod>(modifiers);
}

bool verticalArrow(std::uint8_t usage)
{
    return usage == SDL_SCANCODE_UP || usage == SDL_SCANCODE_DOWN;
}

SDL_Keycode keySymbol(std::uint8_t usage, SDL_Scancode scancode)
{
    if (scancode == SDL_SCANCODE_Y) return SDLK_z;
    if (scancode == SDL_SCANCODE_Z) return SDLK_y;
    // The SDL Switch keyboard map can be empty until a native keyboard is attached.
    if (usage >= 0x04 && usage <= 0x1d) return SDLK_a + usage - 0x04;
    if (usage >= 0x1e && usage <= 0x27) return "1234567890"[usage - 0x1e];
    switch (scancode) {
    case SDL_SCANCODE_RETURN: return SDLK_RETURN;
    case SDL_SCANCODE_ESCAPE: return SDLK_ESCAPE;
    case SDL_SCANCODE_BACKSPACE: return SDLK_BACKSPACE;
    case SDL_SCANCODE_TAB: return SDLK_TAB;
    case SDL_SCANCODE_SPACE: return SDLK_SPACE;
    case SDL_SCANCODE_DELETE: return SDLK_DELETE;
    default: return SDL_SCANCODE_TO_KEYCODE(scancode);
    }
}
} // namespace

SwitchKeyboard::~SwitchKeyboard()
{
    setForeground(false);
}

void SwitchKeyboard::setForeground(bool active)
{
    if (foreground == active) return;
    foreground = active;
    if (active) {
        target = configuredAddress();
        automaticConnect = target != 0;
        nextService = {};
        return;
    }
    cancel();
    closeDriver();
    closeInput();
}

bool SwitchKeyboard::openInput()
{
    if (available()) return true;
    inputProtocolMismatch = false;
    // SM's GetService waits for registration. Probe first so older or missing modules
    // cannot block the editor, and use their named port when present.
    constexpr auto name = smEncodeName(K380_INPUT_SERVICE);
    u8 registered = 0;
    managedInput = R_SUCCEEDED(tipcDispatchInOut(smGetServiceSessionTipc(), SmHasService, name, registered))
                   && (registered & 1);
    if (managedInput) {
        inputResult = smGetService(&input, K380_INPUT_SERVICE);
    } else {
        Handle handle = INVALID_HANDLE;
        inputResult = svcConnectToNamedPort(&handle, K380_INPUT_SERVICE);
        if (R_SUCCEEDED(inputResult)) serviceCreate(&input, handle);
    }
    if (R_FAILED(inputResult)) return false;

    u32 version = 0;
    inputResult = serviceDispatchOut(&input, K380_INPUT_START_EXTENDED, version);
    inputProtocolMismatch = R_SUCCEEDED(inputResult) && version != K380_INPUT_EXTENDED_VERSION;
    if (R_FAILED(inputResult) || inputProtocolMismatch) {
        closeInput();
        return false;
    }

    // Use this session for control commands as well as input capture.
    const u64 query = 0;
    u64 activeAddress = 0;
    addressRefresh = R_SUCCEEDED(serviceDispatchInOut(&input, K380_INPUT_REFRESH_ADDRESS, query, activeAddress));
    return true;
}

void SwitchKeyboard::closeInput()
{
    if (available()) serviceClose(&input);
    channelOpen = false;
    addressRefresh = false;
    scanCapture = false;
    suspendKeys();
}

bool SwitchKeyboard::needsSetup() const
{
    const auto result = R_VALUE(inputResult);
    return inputProtocolMismatch || result == KERNELRESULT(NotFound) ||
           (!managedInput && result == KERNELRESULT(OutOfResource));
}

std::string SwitchKeyboard::inputProblem() const
{
    if (inputProtocolMismatch) return "The KeyboardTaco module needs an update.";
    switch (R_VALUE(inputResult)) {
    case 0:
        return "Waiting for KeyboardTaco...";
    case KERNELRESULT(NotFound):
        return "The KeyboardTaco module must be running.";
    case KERNELRESULT(OutOfSessions):
    case SmOutOfSessions:
        return "KeyboardTaco is in use. Close its test or the other app using it.";
    case KERNELRESULT(OutOfResource):
        return managedInput ? "The Switch IPC session limit was reached."
                            : "Update KeyboardTaco for Home Menu launch.";
    case SmNotAllowed:
        return "The forwarder must allow the ktaco:in service.";
    default:
        char message[64];
        std::snprintf(message, sizeof message, "Could not open KeyboardTaco (%04u-%04u).",
                      2000u + R_MODULE(inputResult), R_DESCRIPTION(inputResult));
        return message;
    }
}

bool SwitchKeyboard::openDriver(bool notifications)
{
    if (!driver) driver = R_SUCCEEDED(btdrvInitialize());
    bool enabled = false;
    if (!driver || R_FAILED(btdrvIsBluetoothEnabled(&enabled))) {
        status = "Could not open the Bluetooth driver.";
        return false;
    }
    if (!enabled) {
        status = "Turn on Bluetooth in System Settings.";
        return false;
    }
    if (!notifications || eventActive(&coreEvent)) return true;

    Service missionControl{};
    u32 version = 0;
    if (R_SUCCEEDED(smGetService(&missionControl, "mc"))) {
        const auto result = serviceDispatchOut(&missionControl, 0, version);
        serviceClose(&missionControl);
        if (R_FAILED(result)) version = 0;
    }
    if (version != 0x001002 || R_FAILED(btdrvInitializeBluetooth(&coreEvent))) {
        status = "Pairing requires MissionControl 0.16.2.";
        return false;
    }
    return true;
}

void SwitchKeyboard::closeDriver()
{
    if (eventActive(&coreEvent)) eventClose(&coreEvent);
    if (driver) btdrvExit();
    if (manager) btmExit();
    driver = manager = false;
}

int SwitchKeyboard::waitMilliseconds() const
{
    if (!foreground) return -1;
    if (channelOpen) return 16;
    return operation == Activity::idle ? 250 : 30;
}

SDL_Keymod SwitchKeyboard::modifiers() const
{
    return keyModifiers(keys.modifiers(), caps);
}

void SwitchKeyboard::suspendKeys()
{
    transitions.clear();
    keys.reset(transitions);
    transitions.clear();
    repeatUsage = 0;
}

void SwitchKeyboard::emitKey(const keyboard_taco::KeyEvent& key, bool repeat)
{
    const auto scancode = static_cast<SDL_Scancode>(key.usage);
    SDL_Event event{};
    event.type = key.pressed ? SDL_KEYDOWN : SDL_KEYUP;
    event.key.state = key.pressed ? SDL_PRESSED : SDL_RELEASED;
    event.key.repeat = repeat;
    event.key.keysym.scancode = scancode;
    event.key.keysym.sym = keySymbol(key.usage, scancode);
    event.key.keysym.mod = keyModifiers(key.modifiers, caps);
    SDL_PushEvent(&event);
    if (!key.pressed) return;

    const char* text = k380KeyText(key.usage, key.modifiers, caps);
    if (!*text) return;
    event = {};
    event.type = SDL_TEXTINPUT;
    SDL_strlcpy(event.text.text, text, sizeof event.text.text);
    SDL_PushEvent(&event);
}

void SwitchKeyboard::pollInput(bool acceptKeys, Clock::time_point now)
{
    for (unsigned i = 0; i < 32; ++i) {
        K380InputFrame frame{};
        inputResult = serviceDispatchOut(&input, K380_INPUT_READ, frame);
        if (R_FAILED(inputResult)) {
            closeInput();
            return;
        }
        channelOpen = frame.channel_open != 0;
        if (frame.dropped || frame.kind == K380_INPUT_RESET || !channelOpen) suspendKeys();
        if (frame.kind == K380_INPUT_EMPTY) break;
        if (!channelOpen || frame.kind != K380_INPUT_REPORT ||
            frame.report[0] != K380_KEYBOARD_REPORT_ID || frame.report_size != K380_KEYBOARD_REPORT_SIZE) continue;

        transitions.clear();
        if (!keys.ingestBootReport(frame.report + 1, frame.report_size - 1, transitions)) {
            suspendKeys();
            continue;
        }
        for (const auto& key : transitions) {
            if (key.usage == SDL_SCANCODE_CAPSLOCK && key.pressed && acceptKeys) caps = !caps;
            if (acceptKeys) emitKey(key, false);
            if (key.usage == repeatUsage && !key.pressed) repeatUsage = 0;
            if (acceptKeys && key.pressed &&
                (*k380KeyText(key.usage, key.modifiers, caps) ||
                 (key.usage >= SDL_SCANCODE_HOME && key.usage <= SDL_SCANCODE_UP) ||
                 key.usage == SDL_SCANCODE_BACKSPACE)) {
                repeatUsage = key.usage;
                repeatAt = now + (verticalArrow(repeatUsage) ? switchArrowRepeatDelay : 430ms);
            }
        }
        if (!acceptKeys) repeatUsage = 0;
    }
    if (acceptKeys && repeatUsage && now >= repeatAt) {
        emitKey({keyboard_taco::Source::BluetoothKeyboard, repeatUsage, true, keys.modifiers()}, true);
        const auto interval = verticalArrow(repeatUsage) ? switchArrowRepeatInterval : 35ms;
        repeatAt += interval;
        if (repeatAt <= now) repeatAt = now + interval;
    }
}

void SwitchKeyboard::update(bool acceptKeys)
{
    if (!foreground) return;
    const auto now = Clock::now();
    if (!available() && now >= nextService) {
        nextService = now + 1s;
        openInput();
    }
    if (!available()) {
        if (operation != Activity::idle) fail("KeyboardTaco service disconnected.");
        return;
    }

    if (!acceptKeys) repeatUsage = 0;
    if (now >= nextInputPoll) {
        nextInputPoll = now + 8ms;
        pollInput(acceptKeys && operation != Activity::loadingAddress && operation != Activity::pairing, now);
    }
    if (!available()) {
        nextService = now + 1s;
        if (operation != Activity::idle) fail("KeyboardTaco service disconnected.");
        return;
    }
    if (channelOpen && (operation == Activity::connecting ||
                       operation == Activity::pairing)) {
        operation = Activity::idle;
        completed = true;
        status.clear();
    }
    if (automaticConnect) {
        automaticConnect = false;
        if (!channelOpen && operation == Activity::idle) reconnect();
    }
    pollBluetooth(now);
}

void SwitchKeyboard::reconnect()
{
    if (channelOpen || !target) return;
    cancel();
    if (!openInput()) return;
    beginConnection(false);
}

void SwitchKeyboard::beginConnection(bool alreadyRequested)
{
    status.clear();
    if (!alreadyRequested && (!openDriver(false) || R_FAILED(btdrvOpenHidConnection(driverAddress(target))))) {
        fail(status.empty() ? "Could not connect. Wake the keyboard or pair it again." : status);
        return;
    }
    operation = Activity::connecting;
    deadline = Clock::now() + 10s;
    status = "Connecting...";
}

void SwitchKeyboard::addDevice(BtdrvAddress address, std::string_view name)
{
    std::string lowered(name);
    std::transform(lowered.begin(), lowered.end(), lowered.begin(), [](unsigned char ch) { return std::tolower(ch); });
    if (lowered.find("k380") == std::string::npos || lowered.find("k380s") != std::string::npos) return;
    const auto value = numericAddress(address);
    if (!value || value == UINT64_C(0xffffffffffff)) return;
    if (candidates.size() < 5 && std::none_of(candidates.begin(), candidates.end(),
                                             [value](const Device& device) { return device.address == value; })) {
        candidates.push_back({value, std::string(name)});
    }
}

void SwitchKeyboard::scanForKeyboards()
{
    cancel();
    candidates.clear();
    status.clear();
    if (!openInput() || !openDriver(true)) return;
    scanCapture = R_SUCCEEDED(serviceDispatch(&input, K380_INPUT_SCAN_BEGIN));
    (void)eventWait(&coreEvent, 0);
    if (R_FAILED(btdrvStartInquiry(UINT32_MAX, 10'000'000'000ULL))) {
        closeScanCapture();
        status = "Could not search. Try again.";
        return;
    }
    inquiryStarted = false;
    operation = Activity::scanning;
    nextStateCheck = Clock::now();
    deadline = nextStateCheck + 10s;
    status = "Hold a numbered button until its light flashes.";
}

void SwitchKeyboard::readScanResults()
{
    if (!scanCapture) return;
    for (u32 index = 0; index < K380_SCAN_CAPACITY; ++index) {
        K380ScanDevice found{};
        if (R_FAILED(serviceDispatchInOut(&input, K380_INPUT_SCAN_READ, index, found)) || !found.present) break;
        BtdrvAddress address{};
        std::memcpy(address.address, found.address, sizeof address.address);
        addDevice(address, bluetoothName(found.name));
    }
}

void SwitchKeyboard::closeScanCapture()
{
    if (!scanCapture) return;
    // Older modules end scan capture when its session closes.
    closeInput();
    nextService = {};
}

void SwitchKeyboard::finishScan()
{
    readScanResults();
    closeScanCapture();
    operation = Activity::idle;
    status = candidates.empty() ? "No K380 found. Try again or enter its address." : "Select your keyboard.";
}

void SwitchKeyboard::pair(u64 address)
{
    if (!address || !foreground) return;
    cancel();
    candidates.clear();
    status.clear();
    if (!openInput() || !openDriver(true)) return;

    const auto previousAddress = configuredAddress();
    u64 activeAddress = 0;
    const u64 query = 0;
    addressRefresh = R_SUCCEEDED(serviceDispatchInOut(&input, K380_INPUT_REFRESH_ADDRESS, query, activeAddress));
    if (!addressRefresh && address != previousAddress) {
        status = "Update the KeyboardTaco module to pair a new address.";
        return;
    }
    if (address != previousAddress && !ktSetupSaveAddress(address)) {
        status = "Could not save the keyboard address to the SD card.";
        return;
    }
    channelOpen = false;
    suspendKeys();
    target = address;
    if (!addressRefresh || activeAddress == target) {
        beginPairing();
    } else {
        pendingAddress = address;
        operation = Activity::loadingAddress;
        deadline = Clock::now() + 3s;
        status = "Preparing the keyboard...";
    }
}

std::optional<bool> SwitchKeyboard::isPaired() const
{
    if (!manager) return std::nullopt;
    BtmDeviceInfoV13 devices[12]{};
    const auto capacity = std::min(sizeof devices / sizeof devices[0],
                                  btmGetServiceSession()->pointer_buffer_size / sizeof devices[0]);
    if (!capacity) return std::nullopt;
    s32 count = 0;
    if (R_FAILED(btmGetDeviceInfo(BtmProfile_None, devices, capacity, &count))) return std::nullopt;
    const auto end = devices + std::clamp(count, 0, static_cast<s32>(capacity));
    if (std::any_of(devices, end, [this](const auto& device) { return numericAddress(device.addr) == target; }))
        return true;
    if (count < 0 || count >= static_cast<s32>(capacity)) return std::nullopt;
    return false;
}

void SwitchKeyboard::beginPairing()
{
    if (!manager) manager = R_SUCCEEDED(btmInitialize());
    bondWasAbsent = isPaired() == false;
    requestedHid = false;
    tryHidAt = {};
    pairingPrompt = Prompt::none;
    (void)eventWait(&coreEvent, 0);
    if (R_FAILED(btdrvCreateBond(driverAddress(target), 0))) {
        fail("Could not start pairing. If this keyboard is saved, try Connect.");
        return;
    }
    operation = Activity::pairing;
    const auto now = Clock::now();
    deadline = now + 25s;
    nextStateCheck = now + 1s;
    status = "Hold a numbered button until its light flashes.";
}

void SwitchKeyboard::confirm()
{
    if (operation != Activity::pairing || pairingPrompt != Prompt::confirm) return;
    if (R_FAILED(btdrvRespondToSspRequest(driverAddress(target), 0, true, 0))) {
        fail("Confirmation failed. Try pairing again.");
        return;
    }
    pairingPrompt = Prompt::confirmed;
    deadline = Clock::now() + 25s;
    tryHidAt = Clock::now() + 4s;
    status = "Pairing confirmed. Connecting...";
}

void SwitchKeyboard::pollBluetooth(Clock::time_point now)
{
    if (operation == Activity::idle) return;
    if (now >= deadline) {
        if (operation == Activity::scanning) {
            (void)btdrvStopInquiry();
            finishScan();
        } else {
            fail(operation == Activity::connecting ? "Could not connect. Wake the keyboard and try again."
                                                   : "Pairing timed out. Try again.");
        }
        return;
    }
    if (operation == Activity::loadingAddress) {
        u64 active = 0;
        if (R_FAILED(serviceDispatchInOut(&input, K380_INPUT_REFRESH_ADDRESS, pendingAddress, active))) {
            fail("Could not update the active keyboard address.");
        } else if (active == pendingAddress) {
            beginPairing();
        }
        return;
    }
    if (operation == Activity::connecting) return;
    if (operation == Activity::scanning && now >= nextStateCheck) {
        readScanResults();
        nextStateCheck = now + 250ms;
    }
    if (eventActive(&coreEvent) && R_SUCCEEDED(eventWait(&coreEvent, 0))) {
        BtdrvEventInfo event{};
        BtdrvEventType type{};
        if (R_SUCCEEDED(btdrvGetEventInfo(&event, sizeof event, &type))) {
            if (operation == Activity::scanning) {
                if (type == BtdrvEventType_InquiryDevice) {
                    const auto& device = event.inquiry_device.v12;
                    addDevice(device.addr, bluetoothName(device.name));
                } else if (type == BtdrvEventType_InquiryStatus) {
                    const auto state = event.inquiry_status.v12.status;
                    if (state == BtdrvInquiryStatus_Started) inquiryStarted = true;
                    if (state == BtdrvInquiryStatus_Stopped && inquiryStarted) finishScan();
                }
            } else if (type == BtdrvEventType_SspRequest && numericAddress(event.ssp_request.v12.addr) == target) {
                const auto& request = event.ssp_request.v12;
                if (request.flag == 1 && pairingPrompt != Prompt::confirmed) {
                    pairingPrompt = Prompt::confirm;
                    status = "Confirm pairing with the selected keyboard.";
                    deadline = now + 30s;
                } else if (request.flag == 0 && request.passkey >= 0 && request.passkey <= 999999) {
                    pairingPrompt = Prompt::number;
                    pairingCode = request.passkey;
                    deadline = now + 30s;
                }
            } else if (type == BtdrvEventType_PairingPinCodeRequest &&
                       numericAddress(event.pairing_pin_code_request.addr) == target) {
                pairingPrompt = Prompt::legacyPin;
                pairingCode = 0;
                deadline = now + 30s;
            }
        }
    }
    if (operation != Activity::pairing) return;
    if (now >= nextStateCheck) {
        const auto saved = isPaired();
        if (bondWasAbsent && saved == true) {
            beginConnection(requestedHid);
            return;
        }
        bondWasAbsent |= saved == false;
        nextStateCheck = now + 1s;
    }
    if (tryHidAt != Clock::time_point{} && now >= tryHidAt) {
        tryHidAt = {};
        requestedHid = R_SUCCEEDED(btdrvOpenHidConnection(driverAddress(target)));
    }
}

void SwitchKeyboard::cancel()
{
    if (driver && operation == Activity::scanning) (void)btdrvStopInquiry();
    if (driver && operation == Activity::pairing) (void)btdrvCancelBond(driverAddress(target));
    closeScanCapture();
    operation = Activity::idle;
    completed = false;
    pairingPrompt = Prompt::none;
    pairingCode = 0;
    status.clear();
}

void SwitchKeyboard::fail(std::string message)
{
    cancel();
    status = std::move(message);
}
