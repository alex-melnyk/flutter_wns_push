#include "toast_content.h"

#include <charconv>
#include <cmath>
#include <iterator>
#include <set>
#include <sstream>

#include "plugin_utils.h"

namespace flutter_wns_push {

namespace {

using flutter::EncodableList;
using flutter::EncodableMap;
using flutter::EncodableValue;

bool StartsWithNoCase(std::string_view text, std::string_view prefix) {
  if (text.size() < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    char a = text[i];
    char b = prefix[i];
    if (a >= 'A' && a <= 'Z') a = static_cast<char>(a - 'A' + 'a');
    if (b >= 'A' && b <= 'Z') b = static_cast<char>(b - 'A' + 'a');
    if (a != b) {
      return false;
    }
  }
  return true;
}

// ` name="escaped value"`.
std::string Attr(const char* name, const std::string& value) {
  return std::string(" ") + name + "=\"" + XmlEscape(value) + "\"";
}

std::string FormatNumber(double value) {
  char buffer[32];
  auto result = std::to_chars(buffer, buffer + sizeof(buffer), value);
  return std::string(buffer, result.ptr);
}

std::string ProgressValueText(const ToastProgressValues& p) {
  return p.indeterminate ? std::string("indeterminate") : FormatNumber(p.value);
}

std::string Indexed(const char* name, size_t index) {
  return std::string(name) + "[" + std::to_string(index) + "]";
}

// A required, non-empty string under `key`.
std::string RequireString(const EncodableMap& map, const char* key,
                          const std::string& name, std::string* out) {
  const std::string* value = GetString(map, key);
  if (value == nullptr) {
    return name + "." + key + " is required";
  }
  if (value->empty()) {
    return name + "." + key + " must not be empty";
  }
  *out = *value;
  return {};
}

// An optional string under `key`: missing is fine, another type is not.
std::string OptionalString(const EncodableMap& map, const char* key,
                           const std::string& name,
                           std::optional<std::string>* out) {
  auto it = map.find(EncodableValue(key));
  if (it == map.end() || it->second.IsNull()) {
    return {};
  }
  const auto* value = std::get_if<std::string>(&it->second);
  if (value == nullptr) {
    return name + "." + key + " must be a string";
  }
  *out = *value;
  return {};
}

// <image .../> for appLogo, heroImage and inlineImages entries.
std::string BuildImage(const EncodableMap& image, const std::string& name,
                       const char* placement, bool allow_circle,
                       std::string* xml) {
  std::string source;
  std::string problem = RequireString(image, "source", name, &source);
  if (!problem.empty()) return problem;
  std::string uri;
  problem = ToastResourceUri(source, ToastResourceKind::kImage,
                             name + ".source", &uri);
  if (!problem.empty()) return problem;
  std::optional<std::string> alt;
  problem = OptionalString(image, "alt", name, &alt);
  if (!problem.empty()) return problem;

  std::string out = "<image";
  if (placement != nullptr) out += Attr("placement", placement);
  out += Attr("src", uri);
  if (alt) out += Attr("alt", *alt);
  if (allow_circle && GetBool(image, "circle", false)) {
    out += Attr("hint-crop", "circle");
  }
  out += "/>";
  *xml += out;
  return {};
}

std::string BuildProgress(const ToastProgressValues& p, ProgressMode mode) {
  const bool bound = mode == ProgressMode::kBound;
  std::string out = "<progress";
  if (p.title) {
    out += Attr("title", bound ? "{progressTitle}" : *p.title);
  }
  // Bound, the value is always a binding, so that an update can switch
  // between a value and "indeterminate".
  out += Attr("value", bound ? "{progressValue}" : ProgressValueText(p));
  if (p.value_label) {
    out += Attr("valueStringOverride",
                bound ? "{progressValueString}" : *p.value_label);
  }
  out += Attr("status", bound ? "{progressStatus}" : p.status);
  out += "/>";
  return out;
}

struct InputIds {
  std::set<std::string> text;
  std::set<std::string> selection;
};

std::string BuildInputs(const EncodableList& inputs, InputIds* ids,
                        std::string* xml) {
  if (inputs.size() > kMaxToastInputs) {
    return "inputs: at most " + std::to_string(kMaxToastInputs) +
           " are allowed, got " + std::to_string(inputs.size());
  }
  for (size_t i = 0; i < inputs.size(); ++i) {
    const std::string name = Indexed("inputs", i);
    const auto* input = std::get_if<EncodableMap>(&inputs[i]);
    if (input == nullptr) return name + " must be a map";
    std::string type;
    std::string problem = RequireString(*input, "type", name, &type);
    if (!problem.empty()) return problem;
    std::string id;
    problem = RequireString(*input, "id", name, &id);
    if (!problem.empty()) return problem;
    if (ids->text.count(id) || ids->selection.count(id)) {
      return name + ".id '" + id + "' is used by another input";
    }
    std::optional<std::string> title;
    problem = OptionalString(*input, "title", name, &title);
    if (!problem.empty()) return problem;

    std::string out = "<input" + Attr("id", id);
    if (type == "text") {
      std::optional<std::string> placeholder;
      std::optional<std::string> default_value;
      problem = OptionalString(*input, "placeholder", name, &placeholder);
      if (problem.empty()) {
        problem = OptionalString(*input, "defaultValue", name, &default_value);
      }
      if (!problem.empty()) return problem;
      out += Attr("type", "text");
      if (title) out += Attr("title", *title);
      if (placeholder) out += Attr("placeHolderContent", *placeholder);
      if (default_value) out += Attr("defaultInput", *default_value);
      out += "/>";
      ids->text.insert(id);
    } else if (type == "selection") {
      const EncodableList* items = GetList(*input, "items");
      if (items == nullptr || items->empty()) {
        return name + ".items must have at least one item";
      }
      if (items->size() > kMaxToastSelectionItems) {
        return name + ".items: at most " +
               std::to_string(kMaxToastSelectionItems) +
               " are allowed, got " + std::to_string(items->size());
      }
      std::optional<std::string> default_id;
      problem = OptionalString(*input, "defaultId", name, &default_id);
      if (!problem.empty()) return problem;
      std::set<std::string> item_ids;
      std::string selections;
      for (size_t j = 0; j < items->size(); ++j) {
        const std::string item_name = name + "." + Indexed("items", j);
        const auto* item = std::get_if<EncodableMap>(&(*items)[j]);
        if (item == nullptr) return item_name + " must be a map";
        std::string item_id;
        std::string content;
        problem = RequireString(*item, "id", item_name, &item_id);
        if (problem.empty()) {
          problem = RequireString(*item, "content", item_name, &content);
        }
        if (!problem.empty()) return problem;
        if (!item_ids.insert(item_id).second) {
          return item_name + ".id '" + item_id + "' is used twice";
        }
        selections +=
            "<selection" + Attr("id", item_id) + Attr("content", content) +
            "/>";
      }
      if (default_id && !item_ids.count(*default_id)) {
        return name + ".defaultId '" + *default_id +
               "' is not the id of one of its items";
      }
      out += Attr("type", "selection");
      if (title) out += Attr("title", *title);
      if (default_id) out += Attr("defaultInput", *default_id);
      out += ">" + selections + "</input>";
      ids->selection.insert(id);
    } else {
      return name + ".type must be 'text' or 'selection', got '" + type + "'";
    }
    *xml += out;
  }
  return {};
}

std::string BuildButtons(const EncodableList& buttons, const InputIds& ids,
                         std::string* xml) {
  if (buttons.size() > kMaxToastButtons) {
    return "buttons: at most " + std::to_string(kMaxToastButtons) +
           " are allowed, got " + std::to_string(buttons.size());
  }
  for (size_t i = 0; i < buttons.size(); ++i) {
    const std::string name = Indexed("buttons", i);
    const auto* button = std::get_if<EncodableMap>(&buttons[i]);
    if (button == nullptr) return name + " must be a map";
    const std::string* kind_value = GetString(*button, "kind");
    const std::string kind = kind_value ? *kind_value : "foreground";

    std::optional<std::string> content;
    std::optional<std::string> arguments;
    std::optional<std::string> input_id;
    std::string problem = OptionalString(*button, "content", name, &content);
    if (problem.empty()) {
      problem = OptionalString(*button, "arguments", name, &arguments);
    }
    if (problem.empty()) {
      problem = OptionalString(*button, "inputId", name, &input_id);
    }
    if (!problem.empty()) return problem;

    std::string out = "<action";
    if (kind == "foreground" || kind == "background") {
      const bool background = kind == "background";
      if (!content || content->empty()) {
        return name + ".content must not be empty";
      }
      if (input_id && !ids.text.count(*input_id)) {
        return name + ".inputId '" + *input_id +
               "' is not the id of a text input";
      }
      out += Attr("content", *content);
      // A background button's arguments carry the plugin's marker: Windows
      // calls the toast activator for it as for a click, and the marker is
      // how the activator tells them apart (it is removed again there).
      const std::string button_arguments = arguments ? *arguments : std::string();
      out += Attr("arguments", background ? kBackgroundArgumentsPrefixUtf8 +
                                                button_arguments
                                          : button_arguments);
      out += Attr("activationType", background ? "background" : "foreground");
      if (input_id) out += Attr("hint-inputId", *input_id);
      if (const std::string* image = GetString(*button, "image")) {
        std::string uri;
        problem = ToastResourceUri(*image, ToastResourceKind::kImage,
                                   name + ".image", &uri);
        if (!problem.empty()) return problem;
        out += Attr("imageUri", uri);
      }
    } else if (kind == "dismiss" || kind == "snooze") {
      if (kind == "snooze" && input_id && !ids.selection.count(*input_id)) {
        return name + ".inputId '" + *input_id +
               "' is not the id of a selection input";
      }
      if (kind == "dismiss" && input_id) {
        return name + ".inputId is not allowed on a dismiss button";
      }
      // An empty content lets Windows show its own localised label.
      out += Attr("content", content ? *content : std::string());
      out += Attr("arguments", kind);
      out += Attr("activationType", "system");
      if (input_id) out += Attr("hint-inputId", *input_id);
    } else {
      return name +
             ".kind must be 'foreground', 'background', 'dismiss' or "
             "'snooze', got '" +
             kind + "'";
    }
    out += "/>";
    *xml += out;
  }
  return {};
}

std::string BuildAudio(const EncodableMap& audio, bool* loop,
                       std::string* xml) {
  if (GetBool(audio, "silent", false)) {
    *xml += "<audio silent=\"true\"/>";
    return {};
  }
  const std::string* source = GetString(audio, "source");
  if (source == nullptr) {
    return "audio needs a source unless it is silent";
  }
  std::string uri;
  std::string problem =
      ToastResourceUri(*source, ToastResourceKind::kAudio, "audio.source", &uri);
  if (!problem.empty()) return problem;
  *loop = GetBool(audio, "loop", false);
  *xml += "<audio" + Attr("src", uri) + (*loop ? Attr("loop", "true") : "") +
          "/>";
  return {};
}

}  // namespace

bool GetBool(const EncodableMap& map, const char* key, bool fallback) {
  auto it = map.find(EncodableValue(key));
  if (it == map.end()) return fallback;
  const bool* value = std::get_if<bool>(&it->second);
  return value ? *value : fallback;
}

const EncodableMap* GetMap(const EncodableMap& map, const char* key) {
  auto it = map.find(EncodableValue(key));
  return it == map.end() ? nullptr : std::get_if<EncodableMap>(&it->second);
}

const EncodableList* GetList(const EncodableMap& map, const char* key) {
  auto it = map.find(EncodableValue(key));
  return it == map.end() ? nullptr : std::get_if<EncodableList>(&it->second);
}

bool GetNumber(const EncodableMap& map, const char* key, double* out) {
  auto it = map.find(EncodableValue(key));
  if (it == map.end()) return false;
  if (const auto* d = std::get_if<double>(&it->second)) {
    *out = *d;
    return true;
  }
  if (const auto* i = std::get_if<int32_t>(&it->second)) {
    *out = *i;
    return true;
  }
  if (const auto* l = std::get_if<int64_t>(&it->second)) {
    *out = static_cast<double>(*l);
    return true;
  }
  return false;
}

bool GetInt64(const EncodableMap& map, const char* key, int64_t* out) {
  auto it = map.find(EncodableValue(key));
  if (it == map.end()) return false;
  if (const auto* i = std::get_if<int32_t>(&it->second)) {
    *out = *i;
    return true;
  }
  if (const auto* l = std::get_if<int64_t>(&it->second)) {
    *out = *l;
    return true;
  }
  return false;
}

std::string FilePathToUri(std::wstring_view path) {
  std::wstring rest;
  std::string prefix;
  if (path.size() >= 3 && ((path[0] >= L'A' && path[0] <= L'Z') ||
                           (path[0] >= L'a' && path[0] <= L'z')) &&
      path[1] == L':' && (path[2] == L'\\' || path[2] == L'/')) {
    prefix = "file:///";
    rest = std::wstring(path);
  } else if (path.size() > 2 && (path[0] == L'\\' || path[0] == L'/') &&
             (path[1] == L'\\' || path[1] == L'/') && path[2] != L'?' &&
             path[2] != L'.') {
    // UNC: \\server\share\... -> file://server/share/...
    prefix = "file://";
    rest = std::wstring(path.substr(2));
  } else {
    return {};
  }
  const std::string utf8 = WideToUtf8(rest);
  std::string out = prefix;
  for (char c : utf8) {
    switch (c) {
      case '\\': out += '/'; break;
      case ' ': out += "%20"; break;
      case '%': out += "%25"; break;
      case '#': out += "%23"; break;
      case '?': out += "%3F"; break;
      default: out += c;
    }
  }
  return out;
}

std::string ToastResourceUri(const std::string& source, ToastResourceKind kind,
                             const std::string& name, std::string* uri) {
  if (source.empty()) {
    return name + " must not be empty";
  }
  const std::wstring wide = Utf8ToWide(source);
  if (wide.empty()) {
    return name + " is not valid UTF-8";
  }
  static constexpr std::string_view kCommon[] = {"file:///", "ms-appx:///",
                                                 "ms-appdata:///"};
  for (auto prefix : kCommon) {
    if (StartsWithNoCase(source, prefix)) {
      *uri = source;
      return {};
    }
  }
  if (kind == ToastResourceKind::kImage &&
      (StartsWithNoCase(source, "http://") ||
       StartsWithNoCase(source, "https://"))) {
    *uri = source;
    return {};
  }
  if (kind == ToastResourceKind::kAudio &&
      StartsWithNoCase(source, "ms-winsoundevent:")) {
    *uri = source;
    return {};
  }
  const std::string file_uri = FilePathToUri(wide);
  if (!file_uri.empty()) {
    *uri = file_uri;
    return {};
  }
  return name +
         (kind == ToastResourceKind::kImage
              ? " must be an absolute file path or a file:///, ms-appx:///, "
                "ms-appdata:///, http:// or https:// URI: "
              : " must be an absolute file path or a ms-winsoundevent:, "
                "file:///, ms-appx:/// or ms-appdata:/// URI: ") +
         source;
}

std::string ParseToastProgress(const EncodableMap& map,
                               const std::string& name,
                               ToastProgressValues* out) {
  ToastProgressValues values;
  const std::string* status = GetString(map, "status");
  if (status == nullptr) {
    return name + ".status is required (it may be empty)";
  }
  values.status = *status;
  values.indeterminate = GetBool(map, "indeterminate", false);
  if (!values.indeterminate) {
    if (!GetNumber(map, "value", &values.value)) {
      return name + ".value is required unless indeterminate is true";
    }
    if (!std::isfinite(values.value) || values.value < 0 ||
        values.value > 1) {
      return name + ".value must be between 0 and 1, got " +
             FormatNumber(values.value);
    }
  }
  std::string problem = OptionalString(map, "title", name, &values.title);
  if (problem.empty()) {
    problem = OptionalString(map, "valueLabel", name, &values.value_label);
  }
  if (!problem.empty()) return problem;
  *out = std::move(values);
  return {};
}

std::vector<std::pair<std::wstring, std::wstring>> ProgressDataValues(
    const ToastProgressValues& progress) {
  std::vector<std::pair<std::wstring, std::wstring>> values{
      {L"progressValue", Utf8ToWide(ProgressValueText(progress))},
      {L"progressStatus", Utf8ToWide(progress.status)},
  };
  if (progress.title) {
    values.emplace_back(L"progressTitle", Utf8ToWide(*progress.title));
  }
  if (progress.value_label) {
    values.emplace_back(L"progressValueString",
                        Utf8ToWide(*progress.value_label));
  }
  return values;
}

std::string BuildRichToast(const EncodableMap& toast, ProgressMode mode,
                           RichToast* out) {
  RichToast result;
  std::string problem;

  // Texts.
  const EncodableList* texts = GetList(toast, "texts");
  if (texts == nullptr || texts->empty()) {
    return "texts must have at least one line";
  }
  if (texts->size() > kMaxToastTexts) {
    return "texts: at most " + std::to_string(kMaxToastTexts) +
           " lines are allowed, got " + std::to_string(texts->size());
  }
  std::string binding;
  for (size_t i = 0; i < texts->size(); ++i) {
    const auto* text = std::get_if<std::string>(&(*texts)[i]);
    if (text == nullptr) return Indexed("texts", i) + " must be a string";
    binding += "<text>" + XmlEscape(*text) + "</text>";
  }
  std::optional<std::string> attribution;
  problem = OptionalString(toast, "attribution", "toast", &attribution);
  if (!problem.empty()) return problem;
  if (attribution) {
    binding += "<text placement=\"attribution\">" + XmlEscape(*attribution) +
               "</text>";
  }

  // Images.
  if (const EncodableMap* logo = GetMap(toast, "appLogo")) {
    problem = BuildImage(*logo, "appLogo", "appLogoOverride", true, &binding);
    if (!problem.empty()) return problem;
  }
  if (const EncodableMap* hero = GetMap(toast, "heroImage")) {
    problem = BuildImage(*hero, "heroImage", "hero", false, &binding);
    if (!problem.empty()) return problem;
  }
  if (const EncodableList* images = GetList(toast, "inlineImages")) {
    if (images->size() > kMaxToastInlineImages) {
      return "inlineImages: at most " + std::to_string(kMaxToastInlineImages) +
             " are allowed, got " + std::to_string(images->size());
    }
    for (size_t i = 0; i < images->size(); ++i) {
      const auto* image = std::get_if<EncodableMap>(&(*images)[i]);
      if (image == nullptr) return Indexed("inlineImages", i) + " must be a map";
      problem = BuildImage(*image, Indexed("inlineImages", i), nullptr, false,
                           &binding);
      if (!problem.empty()) return problem;
    }
  }

  // Progress bar.
  if (const EncodableMap* progress = GetMap(toast, "progress")) {
    ToastProgressValues values;
    problem = ParseToastProgress(*progress, "progress", &values);
    if (!problem.empty()) return problem;
    binding += BuildProgress(values, mode);
    result.progress = std::move(values);
  }

  // Inputs and buttons.
  std::string actions;
  InputIds ids;
  if (const EncodableList* inputs = GetList(toast, "inputs")) {
    problem = BuildInputs(*inputs, &ids, &actions);
    if (!problem.empty()) return problem;
  }
  if (const EncodableList* buttons = GetList(toast, "buttons")) {
    problem = BuildButtons(*buttons, ids, &actions);
    if (!problem.empty()) return problem;
  }

  // Audio.
  std::string audio_xml;
  bool loop = false;
  if (const EncodableMap* audio = GetMap(toast, "audio")) {
    problem = BuildAudio(*audio, &loop, &audio_xml);
    if (!problem.empty()) return problem;
  }

  // Root attributes.
  std::optional<std::string> arguments;
  problem = OptionalString(toast, "arguments", "toast", &arguments);
  if (!problem.empty()) return problem;
  std::string root = "<toast" + Attr("launch", arguments ? *arguments : "");
  if (const std::string* scenario = GetString(toast, "scenario")) {
    if (*scenario == "reminder" || *scenario == "alarm" ||
        *scenario == "incomingCall" || *scenario == "urgent") {
      root += Attr("scenario", *scenario);
      result.urgent = *scenario == "urgent";
    } else if (*scenario != "default") {
      return "scenario must be 'default', 'reminder', 'alarm', "
             "'incomingCall' or 'urgent', got '" +
             *scenario + "'";
    }
  }
  // Looping audio plays only on a long toast.
  if (GetBool(toast, "longDuration", false) || loop) {
    root += Attr("duration", "long");
  }
  root += ">";

  std::string xml = root + "<visual><binding template=\"ToastGeneric\">" +
                    binding + "</binding></visual>";
  if (!actions.empty()) {
    xml += "<actions>" + actions + "</actions>";
  }
  xml += audio_xml;
  xml += "</toast>";
  result.xml = std::move(xml);
  *out = std::move(result);
  return {};
}

bool IsUrgentScenarioSupported(uint32_t build_number) {
  return build_number >= kFirstUrgentScenarioBuild;
}

std::string ValidateScheduledToastId(const std::string* value, bool required,
                                     std::wstring* out) {
  std::wstring id;
  std::string problem = ValidateToastTag(value, "id", required, &id);
  if (!problem.empty()) {
    if (problem.find("at most") != std::string::npos) {
      return "id must be at most " +
             std::to_string(kMaxScheduledToastIdLength) +
             " UTF-16 code units, got " + std::to_string(Utf8ToWide(*value).size());
    }
    return problem;
  }
  if (value != nullptr && id.size() > kMaxScheduledToastIdLength) {
    return "id must be at most " + std::to_string(kMaxScheduledToastIdLength) +
           " UTF-16 code units, got " + std::to_string(id.size());
  }
  if (value != nullptr && out != nullptr) {
    *out = id;
  }
  return {};
}

std::string ValidateDeliveryTime(int64_t delivery_ms, int64_t now_ms) {
  if (delivery_ms <= now_ms) {
    return "deliveryTime must be in the future (it is " +
           std::to_string((now_ms - delivery_ms) / 1000) + " s in the past)";
  }
  return {};
}

int ParseBadgeGlyph(std::string_view name) {
  for (size_t i = 0; i < std::size(kBadgeGlyphNames); ++i) {
    if (name == kBadgeGlyphNames[i]) {
      return static_cast<int>(i);
    }
  }
  return -1;
}

std::string ValidateBadgeCount(int64_t count) {
  if (count < 0 || count > 0x7FFFFFFF) {
    return "count must be between 0 and 2147483647, got " +
           std::to_string(count);
  }
  return {};
}

std::string BuildBadgeXml(const std::string& value) {
  return "<badge value=\"" + XmlEscape(value) + "\"/>";
}

}  // namespace flutter_wns_push
