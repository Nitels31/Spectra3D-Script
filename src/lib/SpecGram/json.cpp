// SpecGram JSON layer: everything goes through yyjson.
#include "specgram.hpp"

#include "../../../third_party/yyjson/src/yyjson.h"

#include <cstdlib>
#include <cstring>
#include <limits>

namespace specgram {

namespace {

// Writes one JSON value with yyjson and returns its text fragment.
std::string fragment_of(const std::function<void(yyjson_mut_doc*, yyjson_mut_val*)>& fill) {
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    if (!doc) return "null";
    yyjson_mut_val* root = yyjson_mut_obj(doc);
    yyjson_mut_doc_set_root(doc, root);
    // fill() may replace the root through a holder object below.
    fill(doc, root);
    size_t len = 0;
    char* text = yyjson_mut_write(doc, 0, &len);
    std::string out = text ? std::string(text, len) : std::string("null");
    if (text) free(text);
    yyjson_mut_doc_free(doc);
    return out;
}

std::string string_fragment(const std::string& value) {
    std::string out;
    yyjson_mut_doc* doc = yyjson_mut_doc_new(nullptr);
    yyjson_mut_val* root = yyjson_mut_strcpy(doc, value.c_str());
    yyjson_mut_doc_set_root(doc, root);
    size_t len = 0;
    char* text = yyjson_mut_write(doc, 0, &len);
    if (text) { out.assign(text, len); free(text); }
    yyjson_mut_doc_free(doc);
    return out.empty() ? "\"\"" : out;
}

std::string key_fragment(const std::string& key) { return string_fragment(key); }

} // namespace

Json Json::parse(const std::string& text) {
    yyjson_doc* doc = yyjson_read(text.c_str(), text.size(), 0);
    if (!doc) return Json();
    Json json;
    json.doc_ = std::shared_ptr<yyjson_doc>(doc, [](yyjson_doc* d) { yyjson_doc_free(d); });
    json.value_ = yyjson_doc_get_root(doc);
    return json;
}

Json Json::from_document(std::shared_ptr<yyjson_doc> doc, yyjson_val* value) {
    Json json;
    json.doc_ = std::move(doc);
    json.value_ = value;
    return json;
}

bool Json::is_object() const { return value_ && yyjson_is_obj(value_); }
bool Json::is_array() const { return value_ && yyjson_is_arr(value_); }
bool Json::is_string() const { return value_ && yyjson_is_str(value_); }
bool Json::is_number() const { return value_ && yyjson_is_num(value_); }
bool Json::is_bool() const { return value_ && yyjson_is_bool(value_); }
bool Json::is_null_value() const { return value_ && yyjson_is_null(value_); }

Json Json::get(const char* key) const {
    if (!is_object() || !key) return Json();
    yyjson_val* child = yyjson_obj_get(value_, key);
    if (!child) return Json();
    Json out;
    out.doc_ = doc_;
    out.value_ = child;
    return out;
}

Json Json::at(std::size_t index) const {
    if (!is_array()) return Json();
    yyjson_val* child = yyjson_arr_get(value_, index);
    if (!child) return Json();
    Json out;
    out.doc_ = doc_;
    out.value_ = child;
    return out;
}

std::size_t Json::size() const {
    if (!value_) return 0;
    if (yyjson_is_obj(value_)) return yyjson_obj_size(value_);
    if (yyjson_is_arr(value_)) return yyjson_arr_size(value_);
    if (yyjson_is_str(value_)) return yyjson_get_len(value_);
    return 0;
}

std::string Json::as_string(const std::string& fallback) const {
    if (!is_string()) return fallback;
    const char* s = yyjson_get_str(value_);
    return s ? std::string(s, yyjson_get_len(value_)) : fallback;
}

int64_t Json::as_int(int64_t fallback) const {
    if (!is_number()) return fallback;
    if (yyjson_is_sint(value_)) return yyjson_get_sint(value_);
    if (yyjson_is_uint(value_)) {
        const uint64_t u = yyjson_get_uint(value_);
        return u > static_cast<uint64_t>(std::numeric_limits<int64_t>::max())
            ? fallback : static_cast<int64_t>(u);
    }
    if (yyjson_is_real(value_)) return static_cast<int64_t>(yyjson_get_real(value_));
    return fallback;
}

double Json::as_double(double fallback) const {
    if (!is_number()) return fallback;
    return yyjson_get_real(value_);
}

bool Json::as_bool(bool fallback) const {
    if (!is_bool()) return fallback;
    return yyjson_is_true(value_);
}

std::string Json::dump() const {
    if (!valid()) return "";
    size_t len = 0;
    char* text = yyjson_val_write(value_, 0, &len);
    if (!text) return "";
    std::string out(text, len);
    free(text);
    return out;
}

std::string Json::dump_pretty() const {
    if (!valid()) return "";
    size_t len = 0;
    char* text = yyjson_val_write(value_, YYJSON_WRITE_PRETTY, &len);
    if (!text) return "";
    std::string out(text, len);
    free(text);
    return out;
}

void Json::for_each_object_impl(const std::function<void(const std::string&, const Json&)>& fn) const {
    if (!is_object()) return;
    yyjson_obj_iter iter;
    yyjson_obj_iter_init(value_, &iter);
    yyjson_val* key = nullptr;
    while ((key = yyjson_obj_iter_next(&iter)) != nullptr) {
        Json child;
        child.doc_ = doc_;
        child.value_ = yyjson_obj_iter_get_val(key);
        fn(std::string(yyjson_get_str(key), yyjson_get_len(key)), child);
    }
}

void Json::for_each_array_impl(const std::function<void(const Json&)>& fn) const {
    if (!is_array()) return;
    yyjson_val* item = nullptr;
    size_t idx = 0;
    size_t max_index = 0;
    yyjson_arr_foreach(value_, idx, max_index, item) {
        Json child;
        child.doc_ = doc_;
        child.value_ = item;
        fn(child);
    }
}

// ---------------------------------------------------------------------------
//  JsonBuilder
// ---------------------------------------------------------------------------

JsonBuilder& JsonBuilder::put(const std::string& key, std::string fragment) {
    for (auto& entry : entries_) {
        if (entry.first == key) { entry.second = std::move(fragment); return *this; }
    }
    entries_.push_back({key, std::move(fragment)});
    return *this;
}

JsonBuilder& JsonBuilder::set(const std::string& key, const std::string& value) {
    return put(key, string_fragment(value));
}
JsonBuilder& JsonBuilder::set(const std::string& key, const char* value) {
    return set(key, std::string(value ? value : ""));
}
JsonBuilder& JsonBuilder::set(const std::string& key, int64_t value) {
    return put(key, fragment_of([value](yyjson_mut_doc* doc, yyjson_mut_val* root) {
        (void)root;
        yyjson_mut_doc_set_root(doc, yyjson_mut_int(doc, (int64_t)value));
    }));
}
JsonBuilder& JsonBuilder::set(const std::string& key, double value) {
    return put(key, fragment_of([value](yyjson_mut_doc* doc, yyjson_mut_val* root) {
        (void)root;
        yyjson_mut_doc_set_root(doc, yyjson_mut_real(doc, value));
    }));
}
JsonBuilder& JsonBuilder::set(const std::string& key, bool value) {
    return put(key, value ? "true" : "false");
}
JsonBuilder& JsonBuilder::set(const std::string& key, const Json& value) {
    return put(key, value.valid() ? value.dump() : std::string("null"));
}
JsonBuilder& JsonBuilder::set_null(const std::string& key) { return put(key, "null"); }

JsonBuilder& JsonBuilder::push(const std::string& value) {
    items_.push_back(string_fragment(value));
    return *this;
}
JsonBuilder& JsonBuilder::push(int64_t value) {
    items_.push_back(fragment_of([value](yyjson_mut_doc* doc, yyjson_mut_val*) {
        yyjson_mut_doc_set_root(doc, yyjson_mut_int(doc, value));
    }));
    return *this;
}
JsonBuilder& JsonBuilder::push(bool value) {
    items_.push_back(value ? "true" : "false");
    return *this;
}
JsonBuilder& JsonBuilder::push(const Json& value) {
    items_.push_back(value.valid() ? value.dump() : std::string("null"));
    return *this;
}

std::string JsonBuilder::str() const {
    std::string out;
    if (array_) {
        out = "[";
        bool first = true;
        for (std::size_t i = 1; i < items_.size(); ++i) {  // items_[0] is the seed
            if (!first) out += ",";
            first = false;
            out += items_[i];
        }
        out += "]";
    } else {
        out = "{";
        bool first = true;
        for (const auto& entry : entries_) {
            if (!first) out += ",";
            first = false;
            out += key_fragment(entry.first);
            out += ":";
            out += entry.second;
        }
        out += "}";
    }
    return out;
}

Json JsonBuilder::build() const { return Json::parse(str()); }

// ---------------------------------------------------------------------------
//  Envelope
// ---------------------------------------------------------------------------

Result<Json> parse_api_envelope(const std::string& body, long http_status) {
    Json root = Json::parse(body);
    if (!root.valid()) {
        Error e;
        e.http_status = (int)http_status;
        e.network = http_status == 0;
        e.description = "invalid JSON from Telegram (HTTP " + std::to_string(http_status) + ")";
        return Result<Json>::failure(e);
    }
    // Trust the envelope's "ok" flag; a proxy may answer HTTP 200 with an
    // error body, and Telegram itself always sets "ok".
    if (root.get("ok").as_bool(false)) {
        Json result = root.get("result");
        if (result.valid()) return Result<Json>::success(result);
        Error e;
        e.http_status = (int)http_status;
        e.description = "missing result in Telegram response";
        return Result<Json>::failure(e);
    }
    Error e;
    e.code = (int)root.get("error_code").as_int(http_status);
    e.http_status = (int)http_status;
    e.description = root.get("description").as_string("Telegram error");
    e.retry_after = (int)root.get("parameters").get("retry_after").as_int(0);
    return Result<Json>::failure(e);
}

std::string Error::to_string() const {
    std::string out;
    if (network) out += "network error";
    if (code != 0) {
        if (!out.empty()) out += " ";
        out += "Telegram error " + std::to_string(code);
    }
    if (http_status != 0) {
        if (!out.empty()) out += " ";
        out += "(HTTP " + std::to_string(http_status) + ")";
    }
    if (!description.empty()) {
        if (!out.empty()) out += ": ";
        out += description;
    }
    if (retry_after > 0) out += " (retry after " + std::to_string(retry_after) + "s)";
    return out.empty() ? std::string("unknown error") : out;
}

const char* version() { return "SpecGram 1.0.0 (yyjson backend)"; }

} // namespace specgram
