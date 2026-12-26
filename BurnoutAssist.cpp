// BurnoutAssist v1.1.0
// Burnout mode for GTA IV Complete Edition 1.2.0.59 (x86). No ScriptHook needed.
//
// While the Burnout Assist key and throttle are held, engine RPM is held at
// 0.95 with the clutch engaged. The burnout ends once vehicle speed reaches 80%
// of the driven wheels' surface speed. No torque or friction values are changed.
//
// Recovery: if the car is rolling backwards and throttle + key are held, the
// game treats the throttle as brake. First gear is then forced, with full gas
// and no brake, until the backward motion stops.
//
// INI: Enable (default 1), AllGears (default 0).
//
// TDM-GCC 32-bit, DLL project:
//   compiler: -std=c++11 -O2 -fno-exceptions -fno-rtti
//   linker:   -static -static-libgcc -static-libstdc++ -s
// Rename the output to BurnoutAssist.asi.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <winver.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static_assert(sizeof(void*) == 4, "Build this plugin as 32-bit (x86)");
typedef uintptr_t uptr;

// ---- Addresses (preferred base 0x400000; g_delta is added at run time) ----
static const uptr IMAGE_BASE = 0x00400000;
static const uptr VA_LOCAL_PLAYER_INDEX = 0x01036F14;
static const uptr VA_PLAYER_INFO_ARRAY = 0x011A8808;
static const uptr VA_C2FDB0 = 0x00C2FDB0; // wheel force calculation
static const uptr VA_CALL_C2FDB0 = 0x00C2FB6B;
static const uptr VA_LOCALIZATION_LOOKUP = 0x008C5BE0;
static const uptr VA_LABEL_CALL_ROW = 0x00B1A2AC;
static const uptr VA_LABEL_CALL_LIST = 0x00B1BB30;
static const uptr VA_MAPPING_FILTER_88 = 0x00B1ACC3; // hidden control row filter
static const uptr VA_CONTROL_MAP_A = 0x016334C8;
static const uptr VA_INPUT_STATE_BASE = 0x018B7A90;
static const uptr VA_INPUT_STATE_BANK = 0x018B7DA0;
static const int  BURNOUT_MAPPING_ROW = 49;

// ---- Vehicle and transmission fields ----
static const uptr V_WHEEL_COUNT = 0x0F84;
static const uptr V_GAS = 0x1078;
static const uptr V_BRAKE = 0x107C;
static const uptr V_MATRIX = 0x20;   // forward axis at matrix + 0x10
static const uptr VT_VELOCITY = 0xEC;   // virtual: get velocity vector
static const uptr V_TYPE = 0x1304; // 0 = car
static const uptr T_RPM = 0x04;
static const uptr T_CLUTCH = 0x10;

static uptr  g_delta = 0;
// Tuned constants
static const float KICK_RPM = 0.95f; // RPM written (limiter is at 1.0)
static const float GRIP_RATIO = 0.83f; // vehicle speed / wheel speed
static const float MIN_WHEEL_SPEED = 2.0f;  // no grip check below this
static const int   FALLBACK_KEY = VK_LSHIFT; // if no menu binding is readable

static bool g_enabled = true;
static bool g_allGears = false;
static char g_iniPath[MAX_PATH];

// ---------------------------------------------------------------------------
// Memory helpers
// ---------------------------------------------------------------------------
template <typename T> static bool Rd(uptr address, T& value)
{
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), (LPCVOID)address,
        &value, sizeof(T), &got) && got == sizeof(T);
}

static bool WriteCode(uptr address, const void* bytes, size_t size)
{
    DWORD oldProtect = 0;
    if (!VirtualProtect((LPVOID)address, size, PAGE_EXECUTE_READWRITE, &oldProtect))
        return false;
    memcpy((void*)address, bytes, size);
    FlushInstructionCache(GetCurrentProcess(), (LPCVOID)address, size);
    DWORD ignored = 0;
    VirtualProtect((LPVOID)address, size, oldProtect, &ignored);
    return true;
}

struct CallPatch
{
    uptr site;
    BYTE original[5];
    bool installed;
};

// A CALL (E8) is replaced only if it targets the expected function.
static bool InstallCallPatch(CallPatch& patch, uptr siteVA, uptr targetVA, void* hook)
{
    const uptr site = siteVA + g_delta;
    BYTE current[5];
    if (!Rd(site, current) || current[0] != 0xE8)
        return false;

    int32_t rel = 0;
    memcpy(&rel, current + 1, sizeof(rel));
    if ((uptr)(site + 5 + rel) != targetVA + g_delta)
        return false;

    BYTE replacement[5] = { 0xE8, 0, 0, 0, 0 };
    const int32_t newRel = (int32_t)((uptr)hook - (site + 5));
    memcpy(replacement + 1, &newRel, sizeof(newRel));

    patch.site = site;
    memcpy(patch.original, current, sizeof(current));
    patch.installed = WriteCode(site, replacement, sizeof(replacement));
    return patch.installed;
}

static void RestoreCallPatch(CallPatch& patch)
{
    if (patch.installed && WriteCode(patch.site, patch.original, sizeof(patch.original)))
        patch.installed = false;
}

// ---------------------------------------------------------------------------
// Version check (version.dll is loaded at run time)
// ---------------------------------------------------------------------------
typedef DWORD(WINAPI* PFN_SizeA)(LPCSTR, LPDWORD);
typedef BOOL(WINAPI* PFN_InfoA)(LPCSTR, DWORD, DWORD, LPVOID);
typedef BOOL(WINAPI* PFN_QueryA)(LPCVOID, LPCSTR, LPVOID*, PUINT);

static bool CheckVersion()
{
    HMODULE dll = LoadLibraryA("version.dll");
    if (!dll) return false;

    PFN_SizeA  getSize = (PFN_SizeA)GetProcAddress(dll, "GetFileVersionInfoSizeA");
    PFN_InfoA  getInfo = (PFN_InfoA)GetProcAddress(dll, "GetFileVersionInfoA");
    PFN_QueryA query = (PFN_QueryA)GetProcAddress(dll, "VerQueryValueA");

    bool ok = false;
    char exePath[MAX_PATH] = {};
    GetModuleFileNameA(NULL, exePath, MAX_PATH);

    DWORD dummy = 0;
    const DWORD size = (getSize && getInfo && query) ? getSize(exePath, &dummy) : 0;
    BYTE* buffer = size ? (BYTE*)malloc(size) : NULL;

    if (buffer && getInfo(exePath, 0, size, buffer)) {
        VS_FIXEDFILEINFO* info = NULL;
        UINT length = 0;
        if (query(buffer, "\\", (LPVOID*)&info, &length) &&
            info && length >= sizeof(VS_FIXEDFILEINFO)) {
            ok = HIWORD(info->dwFileVersionMS) == 1 &&
                LOWORD(info->dwFileVersionMS) == 2 &&
                HIWORD(info->dwFileVersionLS) == 0 &&
                LOWORD(info->dwFileVersionLS) == 59;
        }
    }

    free(buffer);
    FreeLibrary(dll);
    return ok;
}

// ---------------------------------------------------------------------------
// Settings
// ---------------------------------------------------------------------------
static void CreateIniIfMissing()
{
    if (GetFileAttributesA(g_iniPath) != INVALID_FILE_ATTRIBUTES)
        return;

    static const char text[] =
        "[BurnoutAssist]\r\n"
        "; 1 = enabled, 0 = disabled. The entry in the Controls menu stays\r\n"
        "; visible when disabled (see README, Known Issue).\r\n"
        "Enable=1\r\n"
        "\r\n"
        "; 0 = first gear only, 1 = all forward gears, re-applied on upshifts\r\n"
        "AllGears=0\r\n";

    HANDLE file = CreateFileA(g_iniPath, GENERIC_WRITE, 0, NULL,
        CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE)
        return;
    DWORD written = 0;
    WriteFile(file, text, sizeof(text) - 1, &written, NULL);
    CloseHandle(file);
}

static void LoadConfig()
{
    g_enabled = GetPrivateProfileIntA("BurnoutAssist", "Enable", 1, g_iniPath) != 0;
    g_allGears = GetPrivateProfileIntA("BurnoutAssist", "AllGears", 0, g_iniPath) != 0;
}

// ---------------------------------------------------------------------------
// Key binding: row in the Controls menu
// ---------------------------------------------------------------------------
typedef wchar_t* (__thiscall* PFN_Lookup)(void* self, const char* key);
static PFN_Lookup g_originalLookup = NULL;
static wchar_t g_label[] = L"Burnout Assist";

static wchar_t* __fastcall HookControlLabel(void* self, void* /*edx*/, const char* key)
{
    if (key && strcmp(key, "CTRL_136") == 0)
        return g_label;
    return g_originalLookup(self, key);
}

static CallPatch g_rowLabelPatch = {};
static CallPatch g_listLabelPatch = {};

static void InstallMenuLabel()
{
    g_originalLookup = (PFN_Lookup)(VA_LOCALIZATION_LOOKUP + g_delta);
    if (!InstallCallPatch(g_rowLabelPatch, VA_LABEL_CALL_ROW,
        VA_LOCALIZATION_LOOKUP, (void*)&HookControlLabel))
        return;
    if (!InstallCallPatch(g_listLabelPatch, VA_LABEL_CALL_LIST,
        VA_LOCALIZATION_LOOKUP, (void*)&HookControlLabel))
        RestoreCallPatch(g_rowLabelPatch);
}

// Disable the JZ (74 03) that filters out the hidden 0x88 row.
static bool g_rowUnlocked = false;

static bool UnlockMenuRow()
{
    const uptr address = VA_MAPPING_FILTER_88 + g_delta;
    BYTE current[2];
    if (!Rd(address, current) || current[0] != 0x74 || current[1] != 0x03)
        return false;

    const BYTE nops[2] = { 0x90, 0x90 };
    g_rowUnlocked = WriteCode(address, nops, sizeof(nops));
    return g_rowUnlocked;
}

static void RestoreMenuRow()
{
    const uptr address = VA_MAPPING_FILTER_88 + g_delta;
    BYTE current[2];
    if (g_rowUnlocked && Rd(address, current) &&
        current[0] == 0x90 && current[1] == 0x90) {
        const BYTE original[2] = { 0x74, 0x03 };
        WriteCode(address, original, sizeof(original));
        g_rowUnlocked = false;
    }
}

// Reads the key bound in the menu; falls back to Left Shift if unreadable.
static bool TriggerHeld()
{
    WORD scanCode = 0;
    DWORD bank = 0;
    BYTE state = 0;

    if (Rd(VA_CONTROL_MAP_A + g_delta + BURNOUT_MAPPING_ROW * 4 + 2, scanCode) &&
        scanCode != 0 && scanCode <= 0xFF &&
        Rd(VA_INPUT_STATE_BANK + g_delta, bank) && bank <= 1 &&
        Rd(VA_INPUT_STATE_BASE + g_delta + bank * 0x100 + scanCode, state))
        return state != 0;

    return (GetAsyncKeyState(FALLBACK_KEY) & 0x8000) != 0;
}

// ---------------------------------------------------------------------------
// Burnout
// ---------------------------------------------------------------------------
static bool GameFocused()
{
    HWND window = GetForegroundWindow();
    DWORD pid = 0;
    if (window) GetWindowThreadProcessId(window, &pid);
    return pid == GetCurrentProcessId();
}

static uptr PlayerVehicle()
{
    int index = -1;
    uptr info = 0, ped = 0, vehicle = 0;
    BYTE flags = 0;

    if (!Rd(VA_LOCAL_PLAYER_INDEX + g_delta, index) || index < 0 || index >= 32) return 0;
    if (!Rd(VA_PLAYER_INFO_ARRAY + g_delta + index * 4, info) || info < 0x10000) return 0;
    if (!Rd(info + 0x598, ped) || ped < 0x10000) return 0;
    if (!Rd(ped + 0x26C, flags) || (flags & 0x04) == 0) return 0;
    if (!Rd(ped + 0xB30, vehicle) || vehicle < 0x10000) return 0;
    return vehicle;
}

static bool IsFourWheelCar(uptr vehicle)
{
    int type = -1, wheels = 0;
    return Rd(vehicle + V_TYPE, type) && type == 0 &&
        Rd(vehicle + V_WHEEL_COUNT, wheels) && wheels >  2;
}

typedef float(__thiscall* PFN_C2FDB0)(short*, int*, int, float, float, float);
static PFN_C2FDB0 g_originalC2FDB0 = NULL;

typedef const float* (__thiscall* PFN_GetVelocity)(void* self, float* out);

// Signed speed along the car's forward axis, obtained the same way the game
// does it in the caller of the hooked function. Negative = rolling backwards.
static float ForwardSpeed(uptr car)
{
    float buffer[8] = {};
    const uptr vtable = *(const uptr*)car;
    const PFN_GetVelocity getVelocity = *(const PFN_GetVelocity*)(vtable + VT_VELOCITY);
    const float* v = getVelocity((void*)car, buffer);
    const float* forward = (const float*)(*(const uptr*)(car + V_MATRIX) + 0x10);
    return v[0] * forward[0] + v[1] * forward[1] + v[2] * forward[2];
}

// State of the current key press. Releasing the key or changing vehicle resets it.
static short g_gear = 0;          // highest gear seen during this press
static bool  g_kicked = false;    // RPM has been written at least once
static bool  g_slipped = false;   // the wheels actually broke loose
static bool  g_finished = false;  // nothing more to do in this gear
static float g_startWheelSpeed = 0.0f;
static uptr  g_kickVehicle = 0;

static void RestartBurnout()
{
    g_kicked = g_slipped = g_finished = false;
}

static void ResetPress()
{
    RestartBurnout();
    g_gear = 0;
}

// Decides what the first gear of a press and each higher gear may do.
// Downshifting never starts a new burnout.
static void TrackGear(short gear)
{
    if (gear < 1 || gear <= g_gear)
        return;

    if (g_gear == 0) {
        if (gear > 1 && !g_allGears)
            g_finished = true;
    }
    else if (g_allGears) {
        RestartBurnout();
    }
    else {
        g_finished = true;
    }
    g_gear = gear;
}

// __fastcall matches the original __thiscall layout (EDX is unused).
// p4 = surface speed of the driven wheels, p5 = forward speed of the vehicle.
static float __fastcall HookC2FDB0(short* trans, void* /*edx*/, int* vehicle,
    int drivenCount, float p4, float p5, float dt)
{
    const uptr car = (uptr)vehicle;

    if (!GameFocused() || !TriggerHeld()) {
        ResetPress();
    }
    else if (car && car == PlayerVehicle() && IsFourWheelCar(car)) {
        float gas = 0.0f;
        const short gear = *trans; // 0 = reverse, 1+ = forward

        if (car != g_kickVehicle) {
            g_kickVehicle = car;
            ResetPress();
        }

        // Rolling backwards with the throttle held arrives here as brake input.
        float brake = 0.0f;
        if ((gear == 0 || gear == 1) && Rd(car + V_BRAKE, brake) && brake >= 0.5f &&
            ForwardSpeed(car) < -0.1f) {
            // Gas and brake are read again by the caller after this function,
            // so the override applies to the current physics step.
            *trans = 1;
            *(float*)(car + V_GAS) = 1.0f;
            *(float*)(car + V_BRAKE) = 0.0f;
            *(float*)((BYTE*)trans + T_RPM) = KICK_RPM;
            *(float*)((BYTE*)trans + T_CLUTCH) = 1.0f;
            g_gear = 1;
            g_kicked = true;
            g_slipped = true; // end at the first regrip after the recovery
            g_finished = false;
            g_startWheelSpeed = 0.0f;
        }
        else {
            TrackGear(gear);

            if (!g_finished && gear >= 1 && Rd(car + V_GAS, gas) && gas >= 0.5f) {
                float* rpm = (float*)((BYTE*)trans + T_RPM);
                const float wheel = p4; // signed, forward is positive
                const float body = p5;
                const bool firstStep = !g_kicked;

                if (firstStep) {
                    g_startWheelSpeed = wheel;
                }
                else if (wheel > MIN_WHEEL_SPEED) {
                    if (body < wheel * GRIP_RATIO)
                        g_slipped = true;
                    // Stop when the tyres grip again after slipping. Without any
                    // slip: stop at once above first gear; in first gear (heavy
                    // vehicles) stop after the wheels have clearly sped up.
                    else if (g_slipped || gear > 1 ||
                        wheel > g_startWheelSpeed + 2.5f * MIN_WHEEL_SPEED)
                        g_finished = true;
                }

                // Once finished, RPM is left alone and the game brings it down.
                if (!g_finished) {
                    *rpm = KICK_RPM;
                    *(float*)((BYTE*)trans + T_CLUTCH) = 1.0f;
                    g_kicked = true;
                }
            }
        }
    }

    return g_originalC2FDB0(trans, vehicle, drivenCount, p4, p5, dt);
}

static CallPatch g_forcePatch = {};

// ---------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------
static void BuildIniPath(HMODULE module)
{
    char path[MAX_PATH] = {};
    GetModuleFileNameA(module, path, MAX_PATH);

    char* slash = strrchr(path, '\\');
    if (slash) slash[1] = '\0';
    else path[0] = '\0';

    snprintf(g_iniPath, sizeof(g_iniPath), "%sBurnoutAssist.ini", path);
}

static void Initialize(HMODULE module)
{
    BuildIniPath(module);
    CreateIniIfMissing();
    LoadConfig();

    if (!CheckVersion())
        return;

    g_delta = (uptr)GetModuleHandleA(NULL) - IMAGE_BASE;

    // The menu entry is installed even when disabled, so that the saved
    // binding stays visible and editable.
    InstallMenuLabel();
    UnlockMenuRow();

    if (!g_enabled)
        return;

    g_originalC2FDB0 = (PFN_C2FDB0)(VA_C2FDB0 + g_delta);
    InstallCallPatch(g_forcePatch, VA_CALL_C2FDB0, VA_C2FDB0, (void*)&HookC2FDB0);
}

extern "C" BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, LPVOID)
{
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        Initialize(module);
    }
    else if (reason == DLL_PROCESS_DETACH) {
        RestoreCallPatch(g_forcePatch);
        RestoreCallPatch(g_listLabelPatch);
        RestoreCallPatch(g_rowLabelPatch);
        RestoreMenuRow();
    }
    return TRUE;
}
