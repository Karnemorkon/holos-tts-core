#include "mcp.h"

#include <drogon/utils/Utilities.h>
#include <json/json.h>

#include <algorithm>
#include <cmath>
#include <string>
#include <vector>

#include "core/audio.h"
#include "core/text_limits.h"
#include "core/verbalizer.h"

namespace holos::mcp {
namespace {

using drogon::HttpRequestPtr;
using drogon::HttpResponse;
using drogon::HttpResponsePtr;

const char* kSupportedVersions[] = {
    "2026-07-28",
    "2025-11-25",
    "2025-06-18",
    "2025-03-26",
    "2024-11-05",
};
constexpr const char* kLatestVersion = "2026-07-28";

Json::Value json_rpc_result(const Json::Value& id, const Json::Value& result) {
    // MCP 2026-07-28: кожен результат має містити resultType. Старіші ревізії
    // ігнорують зайве поле, тож одна форма підходить для всіх версій.
    Json::Value out = result;
    if (!out.isObject()) out = Json::Value(Json::objectValue);
    out["resultType"] = "complete";
    Json::Value j;
    j["jsonrpc"] = "2.0";
    j["id"] = id;
    j["result"] = out;
    return j;
}

Json::Value json_rpc_error(const Json::Value& id, int code, const std::string& message) {
    Json::Value j;
    j["jsonrpc"] = "2.0";
    j["id"] = id;
    Json::Value err;
    err["code"] = code;
    err["message"] = message;
    j["error"] = err;
    return j;
}

HttpResponsePtr json_response(const Json::Value& j, int status = 200) {
    auto resp = HttpResponse::newHttpJsonResponse(j);
    if (status != 200) resp->setStatusCode(static_cast<drogon::HttpStatusCode>(status));
    return resp;
}

Json::Value parse_tool_result_error(const std::string& text) {
    Json::Value result;
    result["isError"] = true;
    Json::Value content(Json::arrayValue);
    Json::Value c;
    c["type"] = "text";
    c["text"] = text;
    content.append(c);
    result["content"] = content;
    return result;
}

std::string json_to_string(const Json::Value& j) {
    Json::StreamWriterBuilder b;
    b["indentation"] = "";
    return Json::writeString(b, j);
}

Json::Value timings_to_json(const Timings& t) {
    Json::Value j;
    j["parts"] = t.parts;
    j["vb_ms"] = t.vb_ms;
    j["phon_ms"] = t.phon_ms;
    j["ort_ms"] = t.ort_ms;
    j["encode_ms"] = t.encode_ms;
    j["ttfb_ms"] = t.ttfb_ms;
    j["total_ms"] = t.total_ms;
    return j;
}

std::string trim_copy(const std::string& s) {
    const size_t b = s.find_first_not_of(" \t\n\r\f\v");
    if (b == std::string::npos) return "";
    const size_t e = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(b, e - b + 1);
}

VbMode parse_vb_string_strict(const std::string& s, const std::string& field,
                              const std::string& ctx = "") {
    if (s == "neural") return VbMode::Neural;
    if (s == "rule") return VbMode::Rule;
    if (s == "off") return VbMode::Off;
    throw PipelineError(400, ctx + field + ": очікується neural|rule|off (отримано: '" + s + "')");
}

VbMode parse_vb_field(const Json::Value& j, const char* key = "auto_verbalize",
                      const std::string& ctx = "") {
    if (!j.isMember(key) || j[key].isNull()) return VbMode::Neural;
    const Json::Value& v = j[key];
    if (v.isBool()) return v.asBool() ? VbMode::Neural : VbMode::Off;
    if (v.isString()) return parse_vb_string_strict(v.asString(), key, ctx);
    if (v.isIntegral()) return v.asInt() != 0 ? VbMode::Neural : VbMode::Off;
    throw PipelineError(400, ctx + key + ": очікується neural|rule|off");
}

Json::Value info_json(Pipeline& pipeline, const Options& opt) {
    Json::Value j;
    j["status"] = "ok";
    j["engine"] = "holos-tts-core-native";
    j["version"] = opt.version;
    j["provider"] = pipeline.provider();
    j["threads"] = pipeline.synth ? pipeline.synth->intra_threads() : 0;
    const bool lil_ready = pipeline.phonemizer && pipeline.phonemizer->lilstressor_loaded();
    j["stress"] = lil_ready ? "dictionary-lilstressor" : "dictionary-accentor";
    j["lilstressor_loaded"] = lil_ready;
    j["lilstressor"] = pipeline.config().lilstressor;
    j["voices"] = static_cast<int>(pipeline.voice_names.size());
    j["custom_voices"] = static_cast<int>(pipeline.custom_voice_names().size());
    j["cloning"] = pipeline.cloning_ready();
    j["max_text_chars"] = static_cast<Json::UInt64>(opt.max_text_chars);
    j["max_nonstream_chars"] = static_cast<Json::UInt64>(opt.max_nonstream_chars);
    if (pipeline.synth && pipeline.synth->mode() == SynthesizerMode::Bundle) {
        j["model_format"] = "bundle";
        if (auto sr = pipeline.synth->sample_rate()) j["sample_rate"] = static_cast<int>(*sr);
        if (auto spf = pipeline.synth->samples_per_frame())
            j["samples_per_frame"] = static_cast<int>(*spf);
        if (auto mf = pipeline.synth->max_frames()) j["max_frames"] = static_cast<int>(*mf);
        j["streaming"] = pipeline.synth->is_streaming_supported();
    } else {
        j["model_format"] = "legacy";
        j["streaming"] = false;
    }
    j["verbalizer"] = pipeline.verbalizer_summary();
    const auto& cfg = pipeline.config();
    j["models_dir"] = cfg.models_dir;
    j["onnx"] = cfg.onnx;
    j["accentor"] = cfg.accentor;
    j["voice_encoder"] = cfg.voice_encoder;
    j["speakers_dir"] = cfg.speakers_dir;
    j["verbalizer_dir"] = cfg.verbalizer_dir;
    return j;
}

Json::Value tool_definitions() {
    Json::Value tools(Json::arrayValue);

    auto obj = [] {
        Json::Value o(Json::objectValue);
        o["type"] = "object";
        o["properties"] = Json::Value(Json::objectValue);
        return o;
    };
    auto prop = [](Json::Value& o, const char* name, const Json::Value& def) {
        o["properties"][name] = def;
    };
    auto str_prop = [](const char* desc) {
        Json::Value p;
        p["type"] = "string";
        p["description"] = desc;
        return p;
    };
    auto num_prop = [](const char* desc) {
        Json::Value p;
        p["type"] = "number";
        p["description"] = desc;
        return p;
    };
    auto bool_prop = [](const char* desc) {
        Json::Value p;
        p["type"] = "boolean";
        p["description"] = desc;
        return p;
    };
    auto vb_prop = [] {
        Json::Value p;
        p["type"] = "string";
        p["enum"] = Json::Value(Json::arrayValue);
        p["enum"].append("neural");
        p["enum"].append("rule");
        p["enum"].append("off");
        p["description"] = "Автовербалізація цифр/дат/часу (типово neural).";
        return p;
    };

    {
        Json::Value t;
        t["name"] = "synthesize";
        t["description"] =
            "Синтезувати український текст у WAV (24 кГц, mono PCM16). Повертає audio/wav "
            "у base64 та метадані.";
        auto s = obj();
        prop(s, "text", str_prop("Текст для синтезу (10..max_nonstream_chars символів)."));
        prop(s, "voice", str_prop("Голос: пресет, клонований голос або OpenAI-аліас."));
        prop(s, "speed", num_prop("Швидкість 0.25..4.0 (типово 1.0)."));
        prop(s, "raw_stress", bool_prop("Не додавати автонаголос (у тексті вже є +/U+0301)."));
        prop(s, "auto_verbalize", vb_prop());
        s["required"] = Json::Value(Json::arrayValue);
        s["required"].append("text");
        t["inputSchema"] = s;
        tools.append(t);
    }
    {
        Json::Value t;
        t["name"] = "synthesize_dialogue";
        t["description"] =
            "Синтезувати діалог/поліфонію з кількох сегментів (до 200) у один WAV. "
            "start_offset_ms задає абсолютний початок репліки; без нього — послідовно.";
        auto s = obj();
        Json::Value seg;
        seg["type"] = "object";
        seg["properties"] = Json::Value(Json::objectValue);
        prop(seg, "text", str_prop("Текст репліки."));
        prop(seg, "voice", str_prop("Голос репліки (типово перший пресет)."));
        prop(seg, "speed", num_prop("Швидкість 0.25..4.0."));
        prop(seg, "raw_stress", bool_prop("Без автонаголосу."));
        prop(seg, "auto_verbalize", vb_prop());
        prop(seg, "start_offset_ms", num_prop("Абсолютний початок репліки, 0..600000 мс."));
        seg["required"] = Json::Value(Json::arrayValue);
        seg["required"].append("text");
        Json::Value arr;
        arr["type"] = "array";
        arr["description"] = "Сегменти діалогу (1..200).";
        arr["items"] = seg;
        arr["minItems"] = 1;
        arr["maxItems"] = 200;
        prop(s, "segments", arr);
        s["required"] = Json::Value(Json::arrayValue);
        s["required"].append("segments");
        t["inputSchema"] = s;
        tools.append(t);
    }
    {
        Json::Value t;
        t["name"] = "list_voices";
        t["description"] = "Список доступних голосів: пресети, клоновані голоси, default.";
        t["inputSchema"] = obj();
        tools.append(t);
    }
    {
        Json::Value t;
        t["name"] = "clone_voice";
        t["description"] =
            "Створити/перезаписати клонований голос із WAV (base64, PCM/float, до 16 МБ / 60 с).";
        auto s = obj();
        prop(s, "name", str_prop("Назва голосу (1-40 символів: літери/цифри/пробіл/_/-)."));
        prop(s, "audio_base64", str_prop("WAV-аудіо у base64."));
        s["required"] = Json::Value(Json::arrayValue);
        s["required"].append("name");
        s["required"].append("audio_base64");
        t["inputSchema"] = s;
        tools.append(t);
    }
    {
        Json::Value t;
        t["name"] = "delete_voice";
        t["description"] = "Видалити клонований голос за назвою (пресети видалити не можна).";
        auto s = obj();
        prop(s, "name", str_prop("Назва клонованого голосу."));
        s["required"] = Json::Value(Json::arrayValue);
        s["required"].append("name");
        t["inputSchema"] = s;
        tools.append(t);
    }
    {
        Json::Value t;
        t["name"] = "verbalize";
        t["description"] = "Розгорнути цифри/дати/час у слова (neural/rule/off).";
        auto s = obj();
        prop(s, "text", str_prop("Текст для вербалізації."));
        prop(s, "mode", vb_prop());
        s["required"] = Json::Value(Json::arrayValue);
        s["required"].append("text");
        t["inputSchema"] = s;
        tools.append(t);
    }
    {
        Json::Value t;
        t["name"] = "info";
        t["description"] =
            "Стан сервера: версія, провайдер, формат моделі, голоси, клонування, "
            "стрімінг, verbalizer, ліміти тексту.";
        t["inputSchema"] = obj();
        tools.append(t);
    }
    return tools;
}

Json::Value tool_synthesize(Pipeline& pipeline, const Json::Value& args, const Options& opt) {
    const std::string text = args.get("text", "").asString();
    std::string terr;
    if (!holos::text_limits::validate_text(text, opt.max_nonstream_chars, terr))
        throw PipelineError(400, terr);
    float speed = 1.0f;
    if (args.isMember("speed") && !args["speed"].isNull()) {
        if (!args["speed"].isNumeric()) throw PipelineError(400, "speed мусить бути числом");
        speed = static_cast<float>(args["speed"].asDouble());
    }
    if (!valid_speed(speed))
        throw PipelineError(400, "speed мусить бути в діапазоні 0.25-4.0");
    const std::string voice_req = args.get("voice", "").asString();
    const std::string voice = pipeline.pick_voice(voice_req);
    if (voice.empty()) throw PipelineError(400, "Невідомий голос: " + voice_req);
    const bool raw_stress = args.get("raw_stress", false).asBool();
    const VbMode vb = parse_vb_field(args);

    Timings tm;
    std::string vtext;
    auto pcm = pipeline.synthesize_pcm(text, voice, speed, raw_stress, vb, &tm, &vtext);
    if (pcm.empty()) throw PipelineError(500, "синтез повернув порожній аудіопотік");

    auto bytes = holos::wav_bytes(pcm, holos::kSampleRate);
    const std::string b64 = drogon::utils::base64Encode(
        reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    const double duration_sec = static_cast<double>(pcm.size()) / holos::kSampleRate;

    Json::Value meta;
    meta["format"] = "wav";
    meta["sample_rate"] = holos::kSampleRate;
    meta["duration_sec"] = duration_sec;
    meta["voice"] = voice;
    meta["provider"] = pipeline.provider();
    meta["model_format"] =
        pipeline.synth && pipeline.synth->mode() == SynthesizerMode::Bundle ? "bundle" : "legacy";
    meta["verbalized_text"] = vtext;
    meta["timings"] = timings_to_json(tm);

    Json::Value result;
    Json::Value content(Json::arrayValue);
    Json::Value audio;
    audio["type"] = "audio";
    audio["data"] = b64;
    audio["mimeType"] = "audio/wav";
    content.append(audio);
    Json::Value txt;
    txt["type"] = "text";
    txt["text"] = json_to_string(meta);
    content.append(txt);
    result["content"] = content;
    result["isError"] = false;
    return result;
}

Json::Value tool_synthesize_dialogue(Pipeline& pipeline, const Json::Value& args,
                                     const Options& opt) {
    if (!args.isMember("segments") || !args["segments"].isArray())
        throw PipelineError(400, "очікується масив segments");
    const Json::Value& segs = args["segments"];
    if (segs.empty())
        throw PipelineError(400, "очікується масив segments з принаймні одним елементом");
    std::vector<DialogueSegment> reqs;
    reqs.reserve(segs.size());
    for (Json::ArrayIndex i = 0; i < segs.size(); ++i) {
        const Json::Value& s = segs[i];
        if (!s.isObject())
            throw PipelineError(400, "segment " + std::to_string(i) + ": очікується об'єкт");
        DialogueSegment d;
        d.text = s.get("text", "").asString();
        d.voice = s.get("voice", "").asString();
        if (s.isMember("speed") && !s["speed"].isNull()) {
            if (!s["speed"].isNumeric())
                throw PipelineError(400, "segment " + std::to_string(i) +
                                             ": speed мусить бути числом");
            d.speed = static_cast<float>(s["speed"].asDouble());
        }
        d.raw_stress = s.get("raw_stress", false).asBool();
        d.vb_mode = parse_vb_field(s, "auto_verbalize", "segment " + std::to_string(i) + ": ");
        if (s.isMember("start_offset_ms") && !s["start_offset_ms"].isNull()) {
            const auto& off = s["start_offset_ms"];
            if (!off.isNumeric() || !(off.asDouble() >= 0.0) || off.asDouble() > 600000.0)
                throw PipelineError(400, "segment " + std::to_string(i) +
                                             ": start_offset_ms мусить бути 0-600000");
            d.has_offset = true;
            d.offset_ms = off.asDouble();
        }
        reqs.push_back(std::move(d));
    }

    auto res = pipeline.synthesize_dialogue(reqs, opt.max_nonstream_chars);
    auto bytes = holos::wav_bytes(res.pcm, holos::kSampleRate);
    const std::string b64 = drogon::utils::base64Encode(
        reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size());
    const double duration_sec = static_cast<double>(res.pcm.size()) / holos::kSampleRate;

    Json::Value meta;
    meta["format"] = "wav";
    meta["sample_rate"] = holos::kSampleRate;
    meta["duration_sec"] = duration_sec;
    meta["provider"] = pipeline.provider();
    meta["model_format"] =
        pipeline.synth && pipeline.synth->mode() == SynthesizerMode::Bundle ? "bundle" : "legacy";
    Json::Value seg_arr(Json::arrayValue);
    for (const auto& sr : res.segments) {
        Json::Value r;
        r["index"] = sr.index;
        r["voice"] = sr.voice;
        r["speed"] = sr.speed;
        r["text"] = sr.text;
        r["verbalized_text"] = sr.verbalized_text;
        r["duration_sec"] = sr.duration_sec;
        r["start_offset_ms"] = sr.start_offset_ms;
        r["raw_stress"] = sr.raw_stress;
        r["auto_verbalize"] = vb_mode_name(sr.vb_mode);
        seg_arr.append(r);
    }
    meta["segments"] = seg_arr;
    meta["timings"] = timings_to_json(res.timings);

    Json::Value result;
    Json::Value content(Json::arrayValue);
    Json::Value audio;
    audio["type"] = "audio";
    audio["data"] = b64;
    audio["mimeType"] = "audio/wav";
    content.append(audio);
    Json::Value txt;
    txt["type"] = "text";
    txt["text"] = json_to_string(meta);
    content.append(txt);
    result["content"] = content;
    result["isError"] = false;
    return result;
}

Json::Value tool_list_voices(Pipeline& pipeline) {
    Json::Value meta;
    meta["voices"] = Json::Value(Json::arrayValue);
    for (const auto& n : pipeline.all_voice_names()) meta["voices"].append(n);
    meta["presets"] = Json::Value(Json::arrayValue);
    for (const auto& n : pipeline.preset_voice_names()) meta["presets"].append(n);
    meta["custom"] = Json::Value(Json::arrayValue);
    for (const auto& n : pipeline.custom_voice_names()) meta["custom"].append(n);
    meta["default"] = pipeline.preset_voice_names().empty() ? "" : pipeline.preset_voice_names().front();
    meta["cloning"] = pipeline.cloning_ready();

    Json::Value result;
    Json::Value content(Json::arrayValue);
    Json::Value txt;
    txt["type"] = "text";
    txt["text"] = json_to_string(meta);
    content.append(txt);
    result["content"] = content;
    result["isError"] = false;
    return result;
}

Json::Value tool_clone_voice(Pipeline& pipeline, const Json::Value& args) {
    const std::string name = trim_copy(args.get("name", "").asString());
    const std::string b64 = args.get("audio_base64", "").asString();
    if (name.empty()) throw PipelineError(400, "очікується name");
    if (b64.empty()) throw PipelineError(400, "очікується audio_base64 (WAV)");
    const std::string raw = drogon::utils::base64Decode(b64);
    if (raw.empty()) throw PipelineError(400, "некоректний base64");
    auto r = pipeline.clone_voice(name, raw.data(), raw.size());

    Json::Value meta;
    meta["status"] = "ok";
    meta["voice"] = r.voice;
    meta["overwritten"] = r.overwritten;
    meta["sample_rate"] = holos::kSampleRate;
    meta["duration_sec"] = r.duration_sec;
    meta["timings"] = timings_to_json(r.timings);

    Json::Value result;
    Json::Value content(Json::arrayValue);
    Json::Value txt;
    txt["type"] = "text";
    txt["text"] = json_to_string(meta);
    content.append(txt);
    result["content"] = content;
    result["isError"] = false;
    return result;
}

Json::Value tool_delete_voice(Pipeline& pipeline, const Json::Value& args) {
    const std::string name = args.get("name", "").asString();
    if (trim_copy(name).empty()) throw PipelineError(400, "очікується name");
    const std::string removed = pipeline.delete_voice(name);
    Json::Value meta;
    meta["status"] = "ok";
    meta["voice"] = removed;

    Json::Value result;
    Json::Value content(Json::arrayValue);
    Json::Value txt;
    txt["type"] = "text";
    txt["text"] = json_to_string(meta);
    content.append(txt);
    result["content"] = content;
    result["isError"] = false;
    return result;
}

Json::Value tool_verbalize(Pipeline& pipeline, const Json::Value& args) {
    const std::string text = args.get("text", "").asString();
    VbMode mode = VbMode::Neural;
    if (args.isMember("mode") && !args["mode"].isNull()) {
        const Json::Value& v = args["mode"];
        if (v.isString()) mode = parse_vb_string_strict(v.asString(), "mode");
        else if (v.isBool()) mode = v.asBool() ? VbMode::Neural : VbMode::Off;
        else throw PipelineError(400, "mode: очікується neural|rule|off");
    }
    const std::string out = pipeline.verbalize(mode, text);
    Json::Value meta;
    meta["text"] = out;
    meta["changed"] = (out != text);
    meta["mode"] = pipeline.verbalizer_response_mode(mode);

    Json::Value result;
    Json::Value content(Json::arrayValue);
    Json::Value txt;
    txt["type"] = "text";
    txt["text"] = json_to_string(meta);
    content.append(txt);
    result["content"] = content;
    result["isError"] = false;
    return result;
}

Json::Value tool_info(Pipeline& pipeline, const Options& opt) {
    Json::Value result;
    Json::Value content(Json::arrayValue);
    Json::Value txt;
    txt["type"] = "text";
    txt["text"] = json_to_string(info_json(pipeline, opt));
    content.append(txt);
    result["content"] = content;
    result["isError"] = false;
    return result;
}

Json::Value handle_tools_call(Pipeline& pipeline, const Json::Value& params, const Options& opt,
                              bool& is_rpc_error, int& err_code, std::string& err_msg) {
    is_rpc_error = false;
    if (!params.isObject() || !params.isMember("name") || !params["name"].isString()) {
        is_rpc_error = true;
        err_code = -32602;
        err_msg = "tools/call: очікується name";
        return Json::Value();
    }
    const std::string name = params["name"].asString();
    Json::Value args = params.isMember("arguments") && params["arguments"].isObject()
                           ? params["arguments"]
                           : Json::Value(Json::objectValue);
    try {
        if (name == "synthesize") return tool_synthesize(pipeline, args, opt);
        if (name == "synthesize_dialogue") return tool_synthesize_dialogue(pipeline, args, opt);
        if (name == "list_voices") return tool_list_voices(pipeline);
        if (name == "clone_voice") return tool_clone_voice(pipeline, args);
        if (name == "delete_voice") return tool_delete_voice(pipeline, args);
        if (name == "verbalize") return tool_verbalize(pipeline, args);
        if (name == "info") return tool_info(pipeline, opt);
    } catch (const PipelineError& e) {
        return parse_tool_result_error(e.what());
    } catch (const std::exception& e) {
        return parse_tool_result_error(e.what());
    }
    is_rpc_error = true;
    err_code = -32602;
    err_msg = "Невідомий інструмент: " + name;
    return Json::Value();
}

Json::Value discover_result(const Options& opt) {
    Json::Value r;
    r["resultType"] = "complete";
    r["ttlMs"] = 0;
    r["cacheScope"] = "private";
    r["supportedVersions"] = Json::Value(Json::arrayValue);
    for (const char* v : kSupportedVersions) r["supportedVersions"].append(v);
    Json::Value caps;
    caps["tools"] = Json::Value(Json::objectValue);
    r["capabilities"] = caps;
    Json::Value meta;
    Json::Value server_info;
    server_info["name"] = "holos-tts-core";
    server_info["version"] = opt.version;
    meta["io.modelcontextprotocol/serverInfo"] = server_info;
    r["_meta"] = meta;
    r["instructions"] =
        "Український TTS: synthesize, synthesize_dialogue, list_voices, clone_voice, "
        "delete_voice, verbalize, info.";
    return r;
}

}  // namespace

HttpResponsePtr handle_http(const HttpRequestPtr& req, Pipeline& pipeline, const Options& opt) {
    if (!req || req->method() != drogon::Post) {
        auto resp = HttpResponse::newHttpResponse();
        resp->setStatusCode(drogon::k405MethodNotAllowed);
        resp->addHeader("Allow", "POST");
        resp->setContentTypeCode(drogon::CT_APPLICATION_JSON);
        resp->setBody(R"({"detail":"MCP endpoint: використовуйте POST /mcp"})");
        return resp;
    }

    const auto& body = req->getJsonObject();
    if (!body) return json_response(json_rpc_error(Json::Value(), -32700, "Parse error"));
    if (!body->isObject())
        return json_response(json_rpc_error(Json::Value(), -32600, "Invalid Request"));
    const Json::Value& msg = *body;

    const bool has_id = msg.isMember("id");
    const Json::Value id = has_id ? msg["id"] : Json::Value();
    const bool is_notification = !has_id;

    if (!msg.isMember("jsonrpc") || !msg["jsonrpc"].isString() ||
        msg["jsonrpc"].asString() != "2.0" || !msg.isMember("method") ||
        !msg["method"].isString()) {
        if (is_notification) {
            auto resp = HttpResponse::newHttpResponse();
            resp->setStatusCode(drogon::k202Accepted);
            return resp;
        }
        return json_response(json_rpc_error(id, -32600, "Invalid Request"));
    }

    const std::string method = msg["method"].asString();
    const Json::Value params = msg.isMember("params") && msg["params"].isObject()
                                   ? msg["params"]
                                   : Json::Value(Json::objectValue);

    if (is_notification) {
        // notifications/initialized, notifications/cancelled тощо — без відповіді.
        auto resp = HttpResponse::newHttpResponse();
        resp->setStatusCode(drogon::k202Accepted);
        return resp;
    }

    if (method == "ping") {
        return json_response(json_rpc_result(id, Json::Value(Json::objectValue)));
    }
    if (method == "server/discover") {
        return json_response(json_rpc_result(id, discover_result(opt)));
    }
    if (method == "initialize") {
        std::string requested = params.get("protocolVersion", "").asString();
        std::string negotiated = kLatestVersion;
        for (const char* v : kSupportedVersions) {
            if (requested == v) {
                negotiated = v;
                break;
            }
        }
        Json::Value result;
        result["protocolVersion"] = negotiated;
        Json::Value caps;
        Json::Value tools;
        tools["listChanged"] = false;
        caps["tools"] = tools;
        result["capabilities"] = caps;
        Json::Value server_info;
        server_info["name"] = "holos-tts-core";
        server_info["version"] = opt.version;
        result["serverInfo"] = server_info;
        result["instructions"] =
            "Український TTS: synthesize, synthesize_dialogue, list_voices, clone_voice, "
            "delete_voice, verbalize, info.";
        return json_response(json_rpc_result(id, result));
    }
    if (method == "tools/list") {
        Json::Value result;
        result["ttlMs"] = 0;
        result["cacheScope"] = "private";
        result["tools"] = tool_definitions();
        return json_response(json_rpc_result(id, result));
    }
    if (method == "tools/call") {
        bool is_rpc_error = false;
        int err_code = 0;
        std::string err_msg;
        Json::Value result = handle_tools_call(pipeline, params, opt, is_rpc_error, err_code, err_msg);
        if (is_rpc_error) return json_response(json_rpc_error(id, err_code, err_msg));
        return json_response(json_rpc_result(id, result));
    }
    return json_response(json_rpc_error(id, -32601, "Method not found: " + method));
}

}  // namespace holos::mcp
