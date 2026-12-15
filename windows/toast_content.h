#ifndef FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_TOAST_CONTENT_H_
#define FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_TOAST_CONTENT_H_

#include <windows.h>

#include <flutter/encodable_value.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Pure helpers for rich toasts, scheduled toasts and badges. They build and
// check values sent from Dart and do not touch Windows notifications, so they
// can be unit tested.
namespace flutter_wns_push {

// --- Values from Dart maps ---------------------------------------------------

// The value under `key` as a bool, or `fallback` when missing or not a bool.
bool GetBool(const flutter::EncodableMap& map, const char* key, bool fallback);

// The map or list under `key`, or nullptr when missing or of another type.
const flutter::EncodableMap* GetMap(const flutter::EncodableMap& map,
                                    const char* key);
const flutter::EncodableList* GetList(const flutter::EncodableMap& map,
                                      const char* key);

// A number (int32, int64 or double) under `key`. Returns false when missing
// or not a number.
bool GetNumber(const flutter::EncodableMap& map, const char* key, double* out);

// An integer (int32 or int64) under `key`. Returns false when missing or not
// an integer.
bool GetInt64(const flutter::EncodableMap& map, const char* key, int64_t* out);

// --- URIs --------------------------------------------------------------------

// A file: URI for an absolute Windows path (drive letter or UNC), as UTF-8:
// backslashes become slashes, and space, '%', '#' and '?' are
// percent-encoded. "C:\My App\a.png" gives "file:///C:/My%20App/a.png",
// "\\server\share\a.png" gives "file://server/share/a.png". Returns an empty
// string for a path that is not absolute.
std::string FilePathToUri(std::wstring_view path);

// What a toast resource source may be.
enum class ToastResourceKind { kImage, kAudio };

// Checks an image or audio source from Dart and stores the URI to put into
// the toast XML in `uri` (not yet XML-escaped). Accepted: an absolute file
// path (turned into a file: URI), or a URI that starts with file:///,
// ms-appx:///, ms-appdata:///, and for images http:// or https://, for audio
// ms-winsoundevent:. Returns an empty string when valid, otherwise why not.
// `name` is used in the message.
std::string ToastResourceUri(const std::string& source, ToastResourceKind kind,
                             const std::string& name, std::string* uri);

// --- Rich toasts -------------------------------------------------------------

// Progress bar values, from Dart {"status": String, "value": 0..1,
// "indeterminate": bool, "title": String?, "valueLabel": String?}.
struct ToastProgressValues {
  bool indeterminate = false;
  double value = 0;
  std::optional<std::string> title;
  std::optional<std::string> value_label;
  std::string status;
};

// Checks a progress map. Returns an empty string when valid. `status` must be
// a string (it may be empty); `value` must be between 0 and 1 unless
// `indeterminate` is true. `name` is used in the message.
std::string ParseToastProgress(const flutter::EncodableMap& map,
                               const std::string& name,
                               ToastProgressValues* out);

// The NotificationData values of a bound progress bar: progressValue (the
// number, or "indeterminate") and progressStatus always; progressTitle and
// progressValueString when given. Fields that the first toast did not bind
// (title, value label) are not shown by later updates.
std::vector<std::pair<std::wstring, std::wstring>> ProgressDataValues(
    const ToastProgressValues& progress);

// How the progress bar is written into the XML.
enum class ProgressMode {
  // Data binding ({progressValue}, ...): the values are given with the
  // notification (ToastNotification.Data) and can be updated later by tag
  // and group (ToastNotifier.Update). See ProgressDataValues.
  kBound,
  // The values are written into the XML. Used for scheduled toasts, which
  // have no notification data.
  kLiteral,
};

// Limits of the toast schema.
constexpr size_t kMaxToastTexts = 3;
constexpr size_t kMaxToastInlineImages = 3;
constexpr size_t kMaxToastInputs = 5;
constexpr size_t kMaxToastButtons = 5;
constexpr size_t kMaxToastSelectionItems = 5;

// A rich toast built from the Dart WnsToast map.
struct RichToast {
  std::string xml;
  // Set when the toast has a progress bar.
  std::optional<ToastProgressValues> progress;
  // The toast uses the "urgent" scenario (Windows 11 only).
  bool urgent = false;
};

// Builds toast XML from the Dart WnsToast map. Every value is XML-escaped.
// Returns an empty string when the map is valid, otherwise why it is not
// (nothing is stored then). See WnsToast in lib/src/toast.dart for the map.
std::string BuildRichToast(const flutter::EncodableMap& toast,
                           ProgressMode mode, RichToast* out);

// The first Windows build that shows the "urgent" toast scenario (Windows 11).
constexpr uint32_t kFirstUrgentScenarioBuild = 22546;
bool IsUrgentScenarioSupported(uint32_t build_number);

// --- Scheduled toasts --------------------------------------------------------

// Longest ScheduledToastNotification.Id that Windows accepts.
constexpr size_t kMaxScheduledToastIdLength = 16;

// Checks a scheduled toast id, like ValidateToastTag but with at most
// kMaxScheduledToastIdLength UTF-16 code units.
std::string ValidateScheduledToastId(const std::string* value, bool required,
                                     std::wstring* out);

// Checks a delivery time (Unix milliseconds): it must be later than `now_ms`.
// Returns an empty string when valid.
std::string ValidateDeliveryTime(int64_t delivery_ms, int64_t now_ms);

// --- Badges ------------------------------------------------------------------

// Badge glyph names, in the order of
// Microsoft.Windows.BadgeNotifications.BadgeNotificationGlyph.
constexpr const char* kBadgeGlyphNames[] = {
    "none",      "activity", "alarm", "alert",      "attention",
    "available", "away",     "busy",  "error",      "newMessage",
    "paused",    "playing",  "unavailable"};

// The index of `name` in kBadgeGlyphNames (case-sensitive), or -1.
int ParseBadgeGlyph(std::string_view name);

// Checks a badge count: 0 (clears the badge) up to 2^31 - 1. Returns an empty
// string when valid.
std::string ValidateBadgeCount(int64_t count);

// Badge XML for BadgeNotification: <badge value="..."/>, the value (a count
// or a glyph name) XML-escaped.
std::string BuildBadgeXml(const std::string& value);

}  // namespace flutter_wns_push

#endif  // FLUTTER_PLUGIN_FLUTTER_WNS_PUSH_TOAST_CONTENT_H_
