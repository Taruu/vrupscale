// Sets a game's render resolution in SteamVR (see gameres.h).
#include "gameres.h"
#include "core.h"
#include "json.h"
#include "vrlink.h"

#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>
#include <utility>
#include <vector>
#include <tlhelp32.h>

namespace app {

namespace {

const char *const kKey = "resolutionScale";

// SteamVR's own layout: three-space indent, "key" : value.
void Write(const JVal &v, int indent, std::string &out)
{
    const std::string pad(indent + 3, ' ');
    switch (v.kind) {
    case JVal::Obj:
        if (v.members.empty()) { out += "{}"; break; }
        out += "{\n";
        for (size_t i = 0; i < v.members.size(); ++i) {
            out += pad + "\"" + v.members[i].first + "\" : ";
            Write(v.members[i].second, indent + 3, out);
            out += i + 1 < v.members.size() ? ",\n" : "\n";
        }
        out += std::string(indent, ' ') + "}";
        break;
    case JVal::Arr:
        if (v.items.empty()) { out += "[]"; break; }
        out += "[\n";
        for (size_t i = 0; i < v.items.size(); ++i) {
            out += pad;
            Write(v.items[i], indent + 3, out);
            out += i + 1 < v.items.size() ? ",\n" : "\n";
        }
        out += std::string(indent, ' ') + "]";
        break;
    case JVal::Str: out += "\"" + v.raw + "\""; break;
    default: out += v.raw; break;
    }
}

bool ReadAll(const std::wstring &path, std::string &out)
{
    HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz;
    bool ok = GetFileSizeEx(f, &sz) && sz.QuadPart < (64 << 20);
    if (ok) {
        out.resize((size_t)sz.QuadPart);
        DWORD rd = 0;
        ok = out.empty() || (ReadFile(f, &out[0], (DWORD)out.size(), &rd, nullptr) && rd == out.size());
    }
    CloseHandle(f);
    return ok;
}

std::wstring EnvW(const wchar_t *name)
{
    wchar_t buf[1024];
    DWORD n = GetEnvironmentVariableW(name, buf, 1024);
    return (n > 0 && n < 1024) ? std::wstring(buf, n) : std::wstring();
}

int ValueIn(JVal &root, const char *appKey)
{
    JVal *sec = root.kind == JVal::Obj ? root.Find(appKey) : nullptr;
    JVal *v = sec && sec->kind == JVal::Obj ? sec->Find(kKey) : nullptr;
    if (!v || v->kind != JVal::Num) return kResUnset;
    return (int)lround(atof(v->raw.c_str()));
}

// Changes appKey's value in the JSON text; false if the text isn't SteamVR's settings object.
bool EditText(std::string &text, const char *appKey, int value, int *before)
{
    JVal root;
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) text = "{}";
    if (!Parse(text, root) || root.kind != JVal::Obj) return false;
    if (before) *before = ValueIn(root, appKey);
    JVal *sec = root.Find(appKey);
    if (sec && sec->kind != JVal::Obj) return false;
    if (value == kResUnset) {
        if (sec)
            for (size_t i = 0; i < sec->members.size(); ++i)
                if (sec->members[i].first == kKey) {
                    sec->members.erase(sec->members.begin() + i);
                    break;
                }
    } else {
        if (!sec) {
            JVal obj;
            obj.kind = JVal::Obj;
            root.members.push_back({ appKey, obj });
            sec = &root.members.back().second;
        }
        JVal *v = sec->Find(kKey);
        if (!v) {
            sec->members.push_back({ kKey, JVal() });
            v = &sec->members.back().second;
        }
        v->kind = JVal::Num;
        v->raw = std::to_string(value);
    }
    text.clear();
    Write(root, 0, text);
    text += "\n";
    return true;
}

// Sets keys of one section (raw JSON values: a number, true or false) in the settings text.
bool EditSection(std::string &text, const char *section, const std::vector<std::pair<std::string, std::string>> &kv)
{
    JVal root;
    if (text.find_first_not_of(" \t\r\n") == std::string::npos) text = "{}";
    if (!Parse(text, root) || root.kind != JVal::Obj) return false;
    JVal *sec = root.Find(section);
    if (sec && sec->kind != JVal::Obj) return false;
    if (!sec) {
        JVal obj;
        obj.kind = JVal::Obj;
        root.members.push_back({ section, obj });
        sec = &root.members.back().second;
    }
    for (auto &e : kv) {
        JVal *v = sec->Find(e.first.c_str());
        if (!v) {
            sec->members.push_back({ e.first, JVal() });
            v = &sec->members.back().second;
        }
        v->raw = e.second;
        v->kind = (e.second == "true" || e.second == "false") ? JVal::Lit : JVal::Num;
    }
    text.clear();
    Write(root, 0, text);
    text += "\n";
    return true;
}

bool WriteSettingsText(const std::wstring &file, const std::string &text, bool existed, std::wstring &error)
{
    const std::wstring backup = file + L".vrupscalenext-backup";
    if (existed && GetFileAttributesW(backup.c_str())==INVALID_FILE_ATTRIBUTES && !CopyFileW(file.c_str(),backup.c_str(),TRUE)) {
        error=L"Cannot back up the offline settings. No changes made.";
        return false;
    }
    const std::wstring tmp = file + L".vrupscalenext-tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wr = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, text.data(), (DWORD)text.size(), &wr, nullptr) && wr == text.size();
    if (f != INVALID_HANDLE_VALUE) { ok=ok && FlushFileBuffers(f); CloseHandle(f); }
    ok = ok && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        error = L"SteamVR's settings file couldn't be written";
    }
    return ok;
}

bool SetViaFile(const std::wstring &file, const char *appKey, const GameResJob &job, GameResResult &r)
{
    if (file.empty()) {
        r.error = L"SteamVR's settings file wasn't found";
        return false;
    }
    std::string text;
    const bool exists = GetFileAttributesW(file.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (exists && !ReadAll(file, text)) {
        r.error = L"SteamVR's settings file couldn't be read";
        return false;
    }
    int before = kResUnset;
    if (!EditText(text, appKey, job.value, &before)) {
        r.error = L"SteamVR's settings file isn't in the expected format";
        return false;
    }
    r.before = before;
    const std::wstring backup = file + L".vrupscalenext-backup";
    if (exists && GetFileAttributesW(backup.c_str()) == INVALID_FILE_ATTRIBUTES) CopyFileW(file.c_str(), backup.c_str(), TRUE);
    const std::wstring tmp = file + L".vrupscalenext-tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    DWORD wr = 0;
    bool ok = f != INVALID_HANDLE_VALUE && WriteFile(f, text.data(), (DWORD)text.size(), &wr, nullptr) && wr == text.size();
    if (f != INVALID_HANDLE_VALUE) { ok=ok && FlushFileBuffers(f); CloseHandle(f); }
    ok = ok && MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        r.error = L"SteamVR's settings file couldn't be written";
        return false;
    }
    return true;
}

// ---- OpenVR (through vrlink.h's sessions: the IVRSettings function table) ----

struct SettingsFnTable {   // VR_IVRSettings_FnTable, IVRSettings_003 (openvr_capi.h)
    const char *(__stdcall *GetSettingsErrorNameFromEnum)(int err);
    void(__stdcall *SetBool)(const char *section, const char *key, bool v, int *err);
    void(__stdcall *SetInt32)(const char *section, const char *key, int32_t v, int *err);
    void(__stdcall *SetFloat)(const char *section, const char *key, float v, int *err);
    void(__stdcall *SetString)(const char *section, const char *key, const char *v, int *err);
    bool(__stdcall *GetBool)(const char *section, const char *key, int *err);
    int32_t(__stdcall *GetInt32)(const char *section, const char *key, int *err);
    float(__stdcall *GetFloat)(const char *section, const char *key, int *err);
    void(__stdcall *GetString)(const char *section, const char *key, char *buf, uint32_t len, int *err);
    void(__stdcall *RemoveSection)(const char *section, int *err);
    void(__stdcall *RemoveKeyInSection)(const char *section, const char *key, int *err);
};

enum { kSettingsIpcFailed = 1 };

const wchar_t *kNoSettings = L"this SteamVR doesn't offer its settings to other programs";

bool SetViaApi(const char *appKey, const GameResJob &job, GameResResult &r)
{
    VrSession vr;   // never starts SteamVR
    if (!vr.Open(r.error)) return false;
    SettingsFnTable *s = (SettingsFnTable *)vr.Interface("FnTable:IVRSettings_003");
    if (!s) {
        r.error = kNoSettings;
        return false;
    }
    if (job.readBefore) {
        int e = 0;
        int32_t v = s->GetInt32(appKey, kKey, &e);
        r.before = e == 0 ? (int)v : (e == kSettingsIpcFailed ? kResUnknown : kResUnset);
    }
    int e = 0;
    if (job.value == kResUnset) s->RemoveKeyInSection(appKey, kKey, &e);
    else s->SetInt32(appKey, kKey, job.value, &e);
    bool ok = e == 0 || (job.value == kResUnset && e != kSettingsIpcFailed);   // removing what isn't there is fine
    if (!ok) {
        const char *name = s->GetSettingsErrorNameFromEnum ? s->GetSettingsErrorNameFromEnum(e) : nullptr;
        r.error = Fmt(L"SteamVR refused the change (%s)", name ? Widen(name).c_str() : Fmt(L"error %d", e).c_str());
    }
    return ok;
}

} // namespace

bool GetEyeProjection(float out[8], std::wstring &error)
{
    VrSession vr;
    if (!vr.Open(error)) return false;
    // VR_IVRSystem_FnTable (openvr_capi.h): GetRecommendedRenderTargetSize, GetProjectionMatrix,
    // GetProjectionRaw, ... (the first entries have kept their place in every version)
    typedef void(__stdcall * PFN_ProjectionRaw)(int eye, float *l, float *r, float *t, float *b);
    void **sys = nullptr;
    for (const char *v : { "FnTable:IVRSystem_026", "FnTable:IVRSystem_023", "FnTable:IVRSystem_022", "FnTable:IVRSystem_021",
                           "FnTable:IVRSystem_020", "FnTable:IVRSystem_019" }) {
        sys = (void **)vr.Interface(v);
        if (sys) break;
    }
    bool ok = sys != nullptr;
    if (ok) {
        PFN_ProjectionRaw raw = (PFN_ProjectionRaw)sys[2];
        for (int eye = 0; eye < 2; ++eye) raw(eye, &out[eye * 4], &out[eye * 4 + 1], &out[eye * 4 + 2], &out[eye * 4 + 3]);
        for (int i = 0; i < 8; ++i) ok = ok && out[i] == out[i] && fabsf(out[i]) < 100.0f;
        ok = ok && out[1] > out[0] && out[5] > out[4] && out[2] != out[3];
        if (!ok) error = L"SteamVR reported no usable projection";
    } else {
        error = L"this SteamVR doesn't offer IVRSystem to other programs";
    }
    return ok;
}

bool EyeTrackerPresent()
{
    HANDLE h = OpenFileMappingW(FILE_MAP_READ, FALSE, L"VRCFTMemmapData");
    if (h) CloseHandle(h);
    return h != nullptr;
}

std::wstring SteamVrSettingsFile()
{
    std::wstring t = EnvW(L"VRUPSCALE_TEST_VRSETTINGS");   // self-test
    if (!t.empty()) return t;
    // OpenVR's registry of paths names Steam's config folder
    wchar_t base[MAX_PATH];
    DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    std::string text;
    JVal root;
    if (n > 0 && n < MAX_PATH && ReadAll(std::wstring(base, n) + L"\\openvr\\openvrpaths.vrpath", text) && Parse(text, root) &&
        root.kind == JVal::Obj) {
        JVal *cfg = root.Find("config");
        if (cfg && cfg->kind == JVal::Arr)
            for (auto &it : cfg->items)
                if (it.kind == JVal::Str && !it.raw.empty()) return Widen(Unescape(it.raw).c_str()) + L"\\steamvr.vrsettings";
    }
    // else Steam's folder from the registry
    wchar_t steam[MAX_PATH];
    DWORD sz = sizeof(steam);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Valve\\Steam", L"SteamPath", RRF_RT_REG_SZ, nullptr, steam, &sz) == ERROR_SUCCESS) {
        std::wstring p = steam;
        for (auto &c : p)
            if (c == L'/') c = L'\\';
        return p + L"\\config\\steamvr.vrsettings";
    }
    return L"";
}

int ReadGameResolutionFile(const std::wstring &file, const char *appKey)
{
    std::string text;
    JVal root;
    if (file.empty() || !ReadAll(file, text) || !Parse(text, root)) return kResUnknown;
    return ValueIn(root, appKey);
}

// A single owner (the controller mutex) serializes mutations. The journal lives outside
// the profile so a crash, game switch or removed profile cannot hide an outstanding change.
namespace {
struct Journal {
    GlobalRes original{};
    float applied = 0;
    bool committed = false;
};
std::wstring JournalPath() { return DataDir(false) + L"\\resolution.pending"; }

bool SaveJournal(const Journal &j)
{
    char raw[120];
    int n = snprintf(raw, sizeof(raw), "VRN1 %.9g %d %.9g %d\n", j.original.scale,
                     (int)j.original.manual, j.applied, (int)j.committed);
    const auto path = JournalPath(), tmp = path + L".tmp";
    HANDLE f = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_NORMAL | FILE_FLAG_WRITE_THROUGH, nullptr);
    if (f == INVALID_HANDLE_VALUE) return false;
    DWORD wrote = 0;
    bool ok = WriteFile(f, raw, n, &wrote, nullptr) && wrote == (DWORD)n && FlushFileBuffers(f);
    CloseHandle(f);
    return ok && MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}

bool LoadJournal(Journal &j)
{
    std::string raw;
    int manual, committed;
    char extra;
    if (!ReadAll(JournalPath(), raw) || sscanf(raw.c_str(),"VRN1 %f %d %f %d %c",
            &j.original.scale,&manual,&j.applied,&committed,&extra) != 4 ||
        !(j.original.scale >= .05f && j.original.scale <= 10 && j.applied >= .2f && j.applied <= 5) ||
        (unsigned)manual > 1 || (unsigned)committed > 1) return false;
    j.original.manual = manual;
    j.committed = committed;
    return true;
}
bool ReadGlobal(SettingsFnTable *s, GlobalRes &v)
{
    int a=0, b=0;
    v.scale = s->GetFloat("steamvr","supersampleScale",&a);
    v.manual = s->GetBool("steamvr","supersampleManualOverride",&b);
    return !a && !b && v.scale >= .05f && v.scale <= 10;
}
bool SameScale(float a, float b) { return fabsf(a-b) < .00005f; }
}

bool ResolutionPending() { return GetFileAttributesW(JournalPath().c_str()) != INVALID_FILE_ATTRIBUTES; }

GlobalResResult SetGlobalResolution(const char *appKey, const GlobalResJob &job)
{
    GlobalResResult r;
    Journal j;
    const bool pending = ResolutionPending();
    if (job.restore && !pending) { r.ok = true; return r; }
    if (pending && !LoadJournal(j)) {
        r.error = L"Unreadable resolution journal. No changes made.";
        return r;
    }
    const bool running = IsSteamVRRunning() || EnvW(L"VRUPSCALE_TEST_STEAMVR_RUNNING") == L"1";
    GlobalRes cur;
    std::wstring file;
    std::string text;
    VrSession vr;
    SettingsFnTable *s = nullptr;
    if (running) {
        if (!vr.Open(r.error)) return r;
        s = (SettingsFnTable *)vr.Interface("FnTable:IVRSettings_003");
        if (!s || !s->GetFloat || !s->GetBool || !s->SetFloat || !s->SetBool || !s->GetInt32 || !ReadGlobal(s, cur)) {
            r.error = L"Could not read both SteamVR resolution settings.";
            return r;
        }
    } else {
        if (!job.restore) { r.error = L"SteamVR stopped."; return r; }
        file = SteamVrSettingsFile();
        JVal root;
        JVal *sec = !file.empty() && ReadAll(file,text) && Parse(text,root) ? root.Find("steamvr") : nullptr;
        JVal *scale = sec ? sec->Find("supersampleScale") : nullptr;
        JVal *mode = sec ? sec->Find("supersampleManualOverride") : nullptr;
        if (!scale || scale->kind!=JVal::Num || !mode || mode->kind!=JVal::Lit ||
            (mode->raw!="true" && mode->raw!="false")) {
            r.error = L"Cannot verify the offline values. Retry after SteamVR starts.";
            return r;
        }
        char *end;
        cur.scale=strtof(scale->raw.c_str(),&end);
        if (*end || !(cur.scale>=.05f && cur.scale<=10)) {
            r.error=L"Invalid offline scale. No changes made.";
            return r;
        }
        cur.manual = mode->raw == "true";
    }
    if (job.restore) {
        // With a committed change any different pair is an independent edit. In the
        // prepare phase a crash can also leave only the first (scale) write applied.
        const bool original = SameScale(cur.scale,j.original.scale) && cur.manual == j.original.manual;
        const bool owned = SameScale(cur.scale,j.applied) && (cur.manual || (!j.committed && cur.manual==j.original.manual));
        if (!original && !owned) {
            r.conflict = true;
            r.error = L"External resolution edit detected. Preserved the current settings.";
        } else if (!original) {
            if (s) {
                int err=0;
                // Make recovery itself restartable, including a partial restoration.
                j.committed = false;
                if (!SaveJournal(j)) { r.error=L"Cannot prepare restoration."; return r; }
                // If applying the manual flag failed, the scale can still be recovered
                // without another write to that same unavailable flag.
                if (cur.manual!=j.original.manual)
                    s->SetBool("steamvr","supersampleManualOverride",j.original.manual,&err);
                if (!err && !SameScale(cur.scale,j.original.scale))
                    s->SetFloat("steamvr","supersampleScale",j.original.scale,&err);
                GlobalRes after;
                if (err || !ReadGlobal(s,after) || after.manual!=j.original.manual || !SameScale(j.original.scale,after.scale)) {
                    r.error = L"SteamVR has not confirmed restoration. Recovery is pending.";
                    return r;
                }
            } else {
                char number[48];
                snprintf(number,sizeof(number),"%.9g",j.original.scale);
                std::string check;
                if (!ReadAll(file,check) || check != text || IsSteamVRRunning() ||
                    !EditSection(text,"steamvr",{{"supersampleScale",number},{"supersampleManualOverride",j.original.manual?"true":"false"}}) ||
                    !WriteSettingsText(file,text,true,r.error)) {
                    if (r.error.empty()) r.error=L"SteamVR settings changed. Retry restoration.";
                    return r;
                }
            }
        }
        if (!DeleteFileW(JournalPath().c_str())) { r.error=L"Could not clear recovery journal."; return r; }
        r.ok = !r.conflict;
        return r;
    }
    if (pending) {
        // Do not reapply or compound. Caller restores before changing factors.
        r.ok = j.committed && cur.manual && SameScale(cur.scale,j.applied) &&
               SameScale(j.original.scale * job.target,j.applied);
        if (!r.ok) r.error = L"Global settings changed or recovery is pending.";
        r.applied = j.applied;
        return r;
    }
    if (!s || job.checkOnly) { r.error=L"No active resolution change."; return r; }
    j.original = cur;
    r.applied = j.applied = RequestedScale(cur.scale,job.target);
    if (!(j.applied >= .2f && j.applied <= 5 && job.target > 0 && job.target < 1)) {
        r.error = L"Scale outside supported range. Use manual resolution.";
        return r;
    }
    int err=0;
    const int multiplier = s->GetInt32(appKey,kKey,&err);
    if (err && err != 5) { r.error = L"Cannot verify per-game multiplier."; return r; }
    r.perApp = err ? 100 : multiplier;
    if ((job.expectedScale && !SameScale(cur.scale,job.expectedScale)) ||
        (job.expectedApp && r.perApp!=job.expectedApp)) {
        r.error = L"SteamVR resolution changed before the request. No settings changed.";
        return r;
    }
    if (!SaveJournal(j)) { r.error = L"Could not save recovery data. Resolution unchanged."; return r; }
    GlobalRes checked;
    if (!ReadGlobal(s,checked) || checked.manual != cur.manual || !SameScale(cur.scale,checked.scale)) {
        r.error = L"SteamVR settings changed while preparing the request.";
        return r;
    }
    err = 0;
    s->SetFloat("steamvr","supersampleScale",j.applied,&err);
    if (!err && !cur.manual) s->SetBool("steamvr","supersampleManualOverride",true,&err);
    j.committed = true;
    r.ok = !err && ReadGlobal(s,checked) && checked.manual && SameScale(checked.scale,j.applied) && SaveJournal(j);
    if (!r.ok) r.error = L"SteamVR did not confirm both settings. Restoring.";
    return r;
}


GameResResult SetGameResolution(const char *appKey, const GameResJob &job)
{
    GameResResult r;
    r.job = job;
    const bool running = IsSteamVRRunning() || EnvW(L"VRUPSCALE_TEST_STEAMVR_RUNNING") == L"1";
    r.viaApi = running;
    r.ok = running ? SetViaApi(appKey, job, r) : SetViaFile(SteamVrSettingsFile(), appKey, job, r);
    return r;
}

int GameResSelfTest(std::wstring &report)
{
    int fails = 0;
    auto check = [&](bool ok, const wchar_t *what) {
        report += Fmt(L"%s %s\n", ok ? L"ok  " : L"FAIL", what);
        if (!ok) ++fails;
    };
    const char *sample =
        "\xEF\xBB\xBF{\n   \"steamvr\" : {\n      \"supersampleScale\" : 1.5,\n      \"supersampleManualOverride\" : true,\n"
        "      \"lastVersion\" : \"2.7.4\"\n   },\n   \"openvr.tool.steamvr_environments\" : {\n      \"motionSmoothingOverride\" : 0,\n"
        "      \"resolutionScale\" : 100\n   },\n   \"steam.app.438100\" : {\n      \"motionSmoothingOverride\" : 1,\n"
        "      \"resolutionScale\" : 59\n   },\n   \"list\" : [ 1, \"a\\\"b\", { \"x\" : null } ],\n   \"empty\" : {}\n}\n";
    std::string t = sample;
    int before = 0;
    check(EditText(t, kVrchatAppKey, 44, &before) && before == 59, L"reads VRChat's 59% and sets 44%");
    JVal root;
    check(Parse(t, root) && ValueIn(root, kVrchatAppKey) == 44, L"the result parses, with 44%");
    check(ValueIn(root, "openvr.tool.steamvr_environments") == 100, L"other apps' values are kept");
    JVal *ss = root.Find("steamvr");
    JVal *sv = ss ? ss->Find("supersampleScale") : nullptr;
    JVal *lv = ss ? ss->Find("lastVersion") : nullptr;
    check(sv && sv->raw == "1.5" && lv && lv->raw == "2.7.4", L"the global settings are kept as they were");
    JVal *ls = root.Find("list");
    check(ls && ls->kind == JVal::Arr && ls->items.size() == 3 && ls->items[1].raw == "a\\\"b", L"arrays and escapes survive");
    JVal *app = root.Find(kVrchatAppKey);
    JVal *ms = app ? app->Find("motionSmoothingOverride") : nullptr;
    check(ms && ms->raw == "1", L"VRChat's other per-application settings are kept");
    check(EditText(t, kVrchatAppKey, kResUnset, &before) && before == 44, L"removing it reads 44%");
    JVal r2;
    check(Parse(t, r2) && ValueIn(r2, kVrchatAppKey) == kResUnset && r2.Find(kVrchatAppKey), L"removed: VRChat back to 100%");
    std::string fresh = "{\n   \"steamvr\" : {}\n}\n";
    check(EditText(fresh, kVrchatAppKey, 25, &before) && before == kResUnset, L"a file without VRChat's section gets one");
    JVal r3;
    check(Parse(fresh, r3) && ValueIn(r3, kVrchatAppKey) == 25, L"... with 25%");
    std::string bad = "{ \"steamvr\" : { ";
    check(!EditText(bad, kVrchatAppKey, 59, nullptr), L"a broken file is left alone");
    return fails;
}

} // namespace app
