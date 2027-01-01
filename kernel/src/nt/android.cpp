#include "android.hpp"

#include <sys/stat.h>

#include <algorithm>
#include <string>

#include "../fs.hpp"
#include "../log.hpp"
#include "../win32k/host.hpp"
#include "security.hpp"

namespace pn {

namespace {

// Where our app puts the packages (AndroidApps.kt), one folder each, and the name that the placeholder has in all of them.
constexpr std::u16string_view kFolder = u"\\??\\C:\\Data\\Programs\\W10MAndroid\\", kPlaceholder = u"\\android.exe";

// App Settings, which is one of our own apps (apps/settings): our app opens its settings. An app's Id is never this word (AppPackages.kt).
constexpr std::u16string_view kSettings = u"\\??\\C:\\Programs\\W10M\\W10M.Settings\\settings.exe";
constexpr const char* kSettingsId = "settings";

char16_t lower(char16_t c) { return c >= u'A' && c <= u'Z' ? c + 32 : c; }
bool same(std::u16string_view a, std::u16string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char16_t x, char16_t y) { return lower(x) == lower(y); });
}

// COM starts an app's program with -ServerName:<Id of the Application in the manifest>.AppX<hash>.mca. Our app writes Ids of letters and
// digits only. Empty: there is none, or it is not one of ours.
std::string application_id(const std::u16string& cmdline) {
    constexpr std::u16string_view kServer = u"-ServerName:";
    const size_t at = cmdline.find(kServer);
    if (at == std::u16string::npos) return {};
    const size_t begin = at + kServer.size(), end = cmdline.find(u'.', begin);
    if (end == std::u16string::npos || end == begin || end - begin > 64) return {};
    std::string id;
    for (size_t i = begin; i < end; ++i) {
        const char16_t c = cmdline[i];
        if (!(c >= u'0' && c <= u'9') && !(lower(c) >= u'a' && lower(c) <= u'z')) return {};
        id += static_cast<char>(c);
    }
    return id;
}

}  // namespace

bool start_android_app(const std::u16string& image_nt, const std::u16string& cmdline, NTSTATUS& answer) {
    const std::u16string_view image(image_nt);
    const bool settings = same(image, kSettings);
    if (!settings && (image.size() <= kFolder.size() + kPlaceholder.size() || !same(image.substr(0, kFolder.size()), kFolder) ||
                      !same(image.substr(image.size() - kPlaceholder.size()), kPlaceholder))) return false;
    const std::string id = settings ? kSettingsId : application_id(cmdline);
    const bool told = !id.empty() && win32k::tell_display("A " + id);
    PN_INFO("[android] %s %s", id.empty() ? "a placeholder without an app:" : told ? "opens" : "nobody opens", id.empty() ? narrow(cmdline).c_str() : id.c_str());
    // An error for whoever starts it, whether Android opens the app or not: there is no process that could be waited for. The shell shows
    // no message for any error, does not try again, and goes back to where the app was tapped.
    answer = 0xC0000120;  // STATUS_CANCELLED
    return true;
}

NTSTATUS android_ioctl(u32 code, u64 in, u32 in_len) {
    if (code != 0x222000) return st::INVALID_DEVICE_REQUEST;
    const std::u16string text(gp<char16_t>(in), in_len / 2);
    const size_t tab = text.find(u'\t');
    if (tab == std::u16string::npos) return st::INVALID_PARAMETER;
    const std::u16string verb = text.substr(0, tab);
    std::string what = narrow(text.substr(tab + 1));
    if (verb != u"open" && verb != u"share") return st::INVALID_PARAMETER;
    if (what.compare(0, 7, "http://") != 0 && what.compare(0, 8, "https://") != 0) {
        ResolvedPath rp;
        NTSTATUS s = resolve_nt_path(dos_to_nt(text.substr(tab + 1)), rp);
        if (!nt_success(s)) return s;
        struct stat sb;
        if (!rp.exists || stat(rp.host.c_str(), &sb) != 0) return st::OBJECT_NAME_NOT_FOUND;
        if (!S_ISREG(sb.st_mode)) return st::FILE_IS_A_DIRECTORY;
        // Android's program reads it in the caller's place, who must be allowed to.
        if (u32 access = 0x80000000 /*GENERIC_READ*/; !nt_success(s = may_open_file(rp.host, false, access))) return s;
        what = rp.host;
    }
    if (std::any_of(what.begin(), what.end(), [](char c) { return c == '\n'; })) return st::INVALID_PARAMETER;
    return win32k::tell_display(narrow(verb) + " " + what) ? st::SUCCESS : 0xC00000A3 /* STATUS_DEVICE_NOT_READY */;
}

}  // namespace pn
