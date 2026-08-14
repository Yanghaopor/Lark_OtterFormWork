#include "../app/OtterOpenAIResponses.h"

#include <iostream>
#include <memory>
#include <string>
#include <vector>

using namespace Otter::AI;

namespace
{

int g_failures = 0;

void check(bool condition, const char* message)
{
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        ++g_failures;
    }
}

HttpResponse make_http_response(const JsonValue& body, int status = 200)
{
    HttpResponse response;
    response.transportOk = true;
    response.statusCode = status;
    response.body = body.stringify();
    return response;
}

JsonValue make_usage(int inputTokens, int outputTokens)
{
    JsonValue usage = JsonValue::object();
    usage["input_tokens"] = inputTokens;
    usage["output_tokens"] = outputTokens;
    usage["total_tokens"] = inputTokens + outputTokens;

    JsonValue inputDetails = JsonValue::object();
    inputDetails["cached_tokens"] = 1;
    usage["input_tokens_details"] = std::move(inputDetails);

    JsonValue outputDetails = JsonValue::object();
    outputDetails["reasoning_tokens"] = 2;
    usage["output_tokens_details"] = std::move(outputDetails);
    return usage;
}

JsonValue make_text_response(const std::string& id, const std::string& text,
                             int inputTokens = 4, int outputTokens = 2)
{
    JsonValue content = JsonValue::array();
    JsonValue outputText = JsonValue::object();
    outputText["type"] = "output_text";
    outputText["text"] = text;
    content.push_back(std::move(outputText));

    JsonValue message = JsonValue::object();
    message["type"] = "message";
    message["role"] = "assistant";
    message["content"] = std::move(content);

    JsonValue output = JsonValue::array();
    output.push_back(std::move(message));

    JsonValue response = JsonValue::object();
    response["id"] = id;
    response["object"] = "response";
    response["status"] = "completed";
    response["model"] = "test-model";
    response["output"] = std::move(output);
    response["usage"] = make_usage(inputTokens, outputTokens);
    return response;
}

JsonValue make_function_call_response()
{
    JsonValue call = JsonValue::object();
    call["type"] = "function_call";
    call["call_id"] = "call_1";
    call["name"] = "echo";
    call["arguments"] = "{\"value\":\"hello\"}";

    JsonValue output = JsonValue::array();
    output.push_back(std::move(call));

    JsonValue response = JsonValue::object();
    response["id"] = "resp_tool_1";
    response["object"] = "response";
    response["status"] = "completed";
    response["model"] = "test-model";
    response["output"] = std::move(output);
    response["usage"] = make_usage(3, 1);
    return response;
}

JsonValue make_api_error_response(const std::string& message)
{
    JsonValue error = JsonValue::object();
    error["type"] = "invalid_request_error";
    error["code"] = "invalid_request";
    error["message"] = message;

    JsonValue response = JsonValue::object();
    response["error"] = std::move(error);
    return response;
}

class MockTransport final : public IHttpTransport
{
public:
    std::vector<HttpRequest>  requests;
    std::vector<HttpResponse> scriptedResponses;

    HttpResponse send(const HttpRequest& request) override
    {
        requests.push_back(request);
        if (scriptedResponses.empty()) {
            HttpResponse response;
            response.error = "test transport has no scripted response";
            return response;
        }

        HttpResponse response = scriptedResponses.front();
        scriptedResponses.erase(scriptedResponses.begin());
        return response;
    }
};

class StreamingMockTransport final : public IHttpTransport
{
public:
    std::vector<HttpRequest> requests;

    HttpResponse send(const HttpRequest& request) override
    {
        requests.push_back(request);
        HttpResponse response;
        response.error = "streaming test must use send_stream";
        return response;
    }

    HttpResponse send_stream(const HttpRequest& request, const HttpChunkCallback& callback) override
    {
        requests.push_back(request);

        JsonValue responseObject = make_text_response("resp_stream_1", "hello");
        JsonValue completed = JsonValue::object();
        completed["type"] = "response.completed";
        completed["response"] = std::move(responseObject);

        const std::string first =
            "event: response.output_text.delta\r\n"
            "data: {\"type\":\"response.output_text.delta\",\"delta\":\"hel";
        const std::string second = "\"}\r\n\r\n"
                                   "event: response.output_text.delta\r\n"
                                   "data: {\"type\":\"response.output_text.delta\",\"delta\":\"lo\"}\r\n\r\n"
                                   "event: response.completed\r\n"
                                   "data: " + completed.stringify();

        if (!callback(first) || !callback(second)) {
            HttpResponse cancelled;
            cancelled.error = "stream callback cancelled";
            return cancelled;
        }

        HttpResponse response;
        response.transportOk = true;
        response.statusCode = 200;
        return response;
    }
};

ClientConfig test_config()
{
    ClientConfig config;
    config.apiKey = "test-key";
    config.baseUrl = "https://example.test/v1";
    return config;
}

ResponsesRequest text_request()
{
    ResponsesRequest request;
    request.model = "test-model";
    request.instructions = "Reply briefly.";
    request.inputText = "Say hello.";
    return request;
}

void test_json_and_estimate()
{
    JsonParseResult parsed = parse_json("{\"b\":2,\"a\":\"x\\n\"}");
    check(parsed.ok, "JSON parser accepts an object");
    check(parsed.value.stringify() == "{\"a\":\"x\\n\",\"b\":2}",
          "JSON serializer is canonical and escapes text");
    check(detail::sha256_hex("abc")
              == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad",
          "SHA-256 cache key is correct");

    ResponsesRequest request = text_request();
    request.maxOutputTokens = 123;
    TokenEstimate estimate = estimate_tokens(request);
    check(estimate.approximate, "token calculation is marked approximate");
    check(estimate.inputTokens > 0, "token calculation has a positive input estimate");
    check(estimate.maxOutputTokens == 123, "token calculation keeps the output cap");
}

void test_non_streaming_cache()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_cache_1", "cached")));

    ResponseCache cache;
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport, &cache);
    ResponsesRequest request = text_request();

    ResponsesResult first = client.run(request);
    check(first.ok, "non-streaming response succeeds");
    check(first.outputText == "cached", "non-streaming response reads output_text");
    check(first.cacheDisposition == CacheDisposition::Miss, "first cacheable request is a cache miss");
    check(first.usage.available && first.usage.cachedInputTokens == 1 && first.usage.reasoningTokens == 2,
          "usage details are read from the response");
    check(transport->requests.size() == 1u, "first request reaches the transport");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    check(sent.ok && sent.value.find("model") && sent.value.find("model")->string() == "test-model",
          "request serializes the selected model");
    check(sent.ok && sent.value.find("input") && sent.value.find("input")->string() == "Say hello.",
          "request serializes text input");

    ResponsesResult second = client.run(request);
    check(second.ok && second.outputText == "cached", "cached response is returned");
    check(second.cacheDisposition == CacheDisposition::Hit, "second cacheable request is a cache hit");
    check(transport->requests.size() == 1u, "cache hit does not call transport again");
}

// 缓存键只保留"当前提问"（input 的最后一条），历史不参与键值：
// 同一句话重发（哪怕历史已经变了）→ 命中；不同的话 → miss、走新
// 请求。这就是聊天面板里"重发 hi 应该命中，换问题应该拿新回复"的语义
void test_cache_key_uses_current_message()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_key_1", "answer-1")));
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_key_2", "answer-2")));

    ResponseCache cache;
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport, &cache);

    auto question = [](const char* text, const char* history) {
        ResponsesRequest request;
        request.model = "test-model";
        request.instructions = "Reply briefly.";
        if (history && *history) {
            InputMessage context;
            context.role = "assistant";
            context.content = history;
            request.messages.push_back(std::move(context));
        }
        InputMessage msg;
        msg.role = "user";
        msg.content = text;
        request.messages.push_back(std::move(msg));
        return request;
    };

    ResponsesResult first = client.run(question("hi", "前情 A"));
    check(first.ok && first.outputText == "answer-1", "首问到达传输层");
    check(first.cacheDisposition == CacheDisposition::Miss, "首问是缓存 miss");

    // 同一句话再问，历史已经不一样 → 仍应命中（键只看当前提问）
    ResponsesResult repeat = client.run(question("hi", "前情 A\n回复-1"));
    check(repeat.ok && repeat.outputText == "answer-1", "同一句话复用缓存回复");
    check(repeat.cacheDisposition == CacheDisposition::Hit, "同一句话命中缓存");
    check(transport->requests.size() == 1u, "命中不再调用传输层");

    // 换一句不同的话 → 必须 miss 并拿到新回复
    ResponsesResult other = client.run(question("你好", "前情 A\n回复-1"));
    check(other.ok && other.outputText == "answer-2", "不同的话到达传输层");
    check(other.cacheDisposition == CacheDisposition::Miss, "不同的话是缓存 miss");
    check(transport->requests.size() == 2u, "不同的话重新调用传输层");
}

// 服务端 prompt 缓存的三个前提条件必须真的落进请求体。这三项任何
// 一项缺失都会让 cached_tokens 恒为 0（"AI 缓存为 0"的根因）：
//   1. prompt_cache_key —— 缓存分片路由键
//   2. instructions —— 每轮逐字节相同的稳定前缀
//   3. prompt_cache_retention —— 保留策略
void test_prompt_cache_fields_are_sent()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_pc_1", "ok")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);   // 本地缓存关闭

    ResponsesRequest request = text_request();
    request.cacheDialect = CacheDialect::OpenAIExplicit;   // 5.6+ 才发，与端点无关
    request.promptCacheKey = "larkbook-chat-1234-5678";
    request.promptCacheRetention = "in_memory";

    ResponsesResult result = client.run(request);
    check(result.ok, "带 prompt 缓存字段的请求正常返回");
    check(transport->requests.size() == 1u, "请求到达传输层");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    check(sent.ok, "请求体是合法 JSON");

    const JsonValue* key = sent.ok ? sent.value.find("prompt_cache_key") : nullptr;
    check(key && key->is_string() && key->string() == "larkbook-chat-1234-5678",
          "prompt_cache_key 落进请求体");

    const JsonValue* retention = sent.ok ? sent.value.find("prompt_cache_retention") : nullptr;
    check(retention && retention->string() == "in_memory",
          "prompt_cache_retention 落进请求体");

    const JsonValue* instructions = sent.ok ? sent.value.find("instructions") : nullptr;
    check(instructions && instructions->is_string() && !instructions->string().empty(),
          "instructions（稳定前缀）落进请求体");

    // 本地缓存没传 → disposition 必须是 Disabled，不能谎报 miss/hit
    check(result.cacheDisposition == CacheDisposition::Disabled,
          "没有本地 ResponseCache 时 disposition 是 disabled");
}

// 稳定前缀的意义在于"逐字节相同"。同一段 instructions + 相同历史前缀
// 序列化出来的字节必须完全一致，否则服务端逐 token 比对时会失配
void test_stable_prefix_serialization()
{
    ResponsesRequest a;
    a.model = "test-model";
    a.instructions = "固定系统提示词";
    a.promptCacheKey = "k-1";
    InputMessage m1;
    m1.role = "user";
    m1.content = "第一句";
    a.messages.push_back(m1);

    ResponsesRequest b = a;
    InputMessage m2;
    m2.role = "assistant";
    m2.content = "第一句的回复";
    b.messages.push_back(m2);

    const std::string first = a.to_json().stringify();
    const std::string second = b.to_json().stringify();

    // instructions 段在两次序列化里必须字节相同
    const std::string marker = "\"instructions\":\"\xe5\x9b\xba\xe5\xae\x9a\xe7\xb3\xbb\xe7\xbb\x9f\xe6\x8f\x90\xe7\xa4\xba\xe8\xaf\x8d\"";
    check(first.find(marker) != std::string::npos
          && second.find(marker) != std::string::npos,
          "instructions 在追加历史后仍逐字节相同");

    // 追加一轮历史只应该在 input 数组末尾增加内容，前面的部分不变
    check(second.size() > first.size(), "追加历史后请求体变长");
}

// 滑动窗口 vs 整块淘汰：面板 build_conversation 的核心不变量。
// 这里用纯数学复刻两种策略，证明滑动窗口每轮都会改变窗口起点（=改变
// 请求前缀 = 缓存永久失效），而整块淘汰在两次修剪之间起点恒定。
void test_history_window_is_block_evicted()
{
    const size_t kHardLimit = 32u;
    const size_t kKeepAfterTrim = 16u;

    // 老策略：start = size - 20，每轮都在动
    size_t slidingChanges = 0u;
    size_t prevSliding = 0u;
    for (size_t size = 21u; size <= 40u; ++size) {
        size_t start = size > 20u ? size - 20u : 0u;
        if (size > 21u && start != prevSliding) ++slidingChanges;
        prevSliding = start;
    }
    check(slidingChanges == 19u,
          "滑动窗口每增加一条消息就改变窗口起点（前缀每轮都失效）");

    // 新策略：整块推进
    size_t windowStart = 0u;
    size_t blockChanges = 0u;
    size_t prevBlock = 0u;
    for (size_t size = 1u; size <= 40u; ++size) {
        if (size > kHardLimit) {
            size_t desired = size - kKeepAfterTrim;
            if (desired > windowStart) windowStart = desired;
        }
        if (size > 1u && windowStart != prevBlock) ++blockChanges;
        prevBlock = windowStart;
    }
    check(blockChanges <= 8u,
          "整块淘汰在 40 轮里只改动少数几次窗口起点");
    check(windowStart == 40u - kKeepAfterTrim,
          "整块淘汰后窗口保留固定条数的历史");

    // 窗口起点只能前进，绝不后退（后退会把已经淘汰的历史又塞回去，
    // 前缀同样失效）
    size_t monotonic = 0u;
    bool everWentBack = false;
    for (size_t size = 1u; size <= 60u; ++size) {
        size_t before = monotonic;
        if (size > kHardLimit) {
            size_t desired = size - kKeepAfterTrim;
            if (desired > monotonic) monotonic = desired;
        }
        if (monotonic < before) everWentBack = true;
    }
    check(!everWentBack, "窗口起点单调不减");
}

// GPT-5.6+ 的显式缓存断点。5.6 起服务端只在标记处缓存，不再回退到
// 最长匹配的未标记前缀 —— 断点没标或标错位置，cached_tokens 恒为 0。
void test_explicit_cache_breakpoint_serialization()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_bp_1", "ok")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request;
    request.model = "gpt-5.6-luna";
    request.instructions = "稳定前缀";
    request.cacheDialect = CacheDialect::OpenAIExplicit;

    // user₁ / assistant₁ / user₂ —— 断点应该落在 user₁（倒数第二条 user）
    InputMessage u1; u1.role = "user";      u1.content = "第一问";
    u1.cacheBreakpoint = true;
    InputMessage a1; a1.role = "assistant"; a1.content = "第一答";
    InputMessage u2; u2.role = "user";      u2.content = "第二问";
    request.messages.push_back(u1);
    request.messages.push_back(a1);
    request.messages.push_back(u2);

    PromptCacheOptions options;
    request.promptCacheOptions = options;
    request.promptCacheKey = "k-bp";

    ResponsesResult result = client.run(request);
    check(result.ok, "带显式断点的请求正常返回");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    check(sent.ok, "请求体是合法 JSON");

    // prompt_cache_options 落进请求体
    const JsonValue* opts = sent.ok ? sent.value.find("prompt_cache_options") : nullptr;
    check(opts && opts->is_object(), "prompt_cache_options 是 object");
    if (opts && opts->is_object()) {
        const JsonValue* mode = opts->find("mode");
        const JsonValue* ttl = opts->find("ttl");
        check(mode && mode->string() == "explicit",
              "mode=explicit（关掉挂在最新提问上的隐式断点）");
        check(ttl && ttl->string() == "30m", "ttl=30m（目前唯一支持值）");
    }

    // 5.6+ 上不该同时发已废弃的 prompt_cache_retention
    check(sent.ok && sent.value.find("prompt_cache_retention") == nullptr,
          "显式缓存模式下不发已废弃的 prompt_cache_retention");

    const JsonValue* input = sent.ok ? sent.value.find("input") : nullptr;
    check(input && input->is_array() && input->array_items().size() == 3u,
          "三条消息都进了 input");
    if (!input || !input->is_array() || input->array_items().size() != 3u) return;

    const JsonValue::Array& items = input->array_items();

    // 标了断点的消息：content 必须展开成块数组，断点挂在块上
    const JsonValue* c0 = items[0].find("content");
    check(c0 && c0->is_array() && c0->array_items().size() == 1u,
          "标断点的消息 content 展开成内容块数组");
    if (c0 && c0->is_array() && c0->array_items().size() == 1u) {
        const JsonValue& block = c0->array_items()[0];
        const JsonValue* type = block.find("type");
        const JsonValue* text = block.find("text");
        const JsonValue* bp = block.find("prompt_cache_breakpoint");
        check(type && type->string() == "input_text", "块类型是 input_text");
        check(text && text->string() == "第一问", "块保留原文本");
        check(bp && bp->is_object(), "块上挂了 prompt_cache_breakpoint");
        if (bp && bp->is_object()) {
            const JsonValue* m = bp->find("mode");
            check(m && m->string() == "explicit", "断点 mode=explicit");
        }
    }

    // 没标断点的消息保持裸字符串，不要无谓地改变前缀字节
    const JsonValue* c1 = items[1].find("content");
    const JsonValue* c2 = items[2].find("content");
    check(c1 && c1->is_string() && c1->string() == "第一答",
          "assistant 消息保持裸字符串（output_text 挂不了断点）");
    check(c2 && c2->is_string() && c2->string() == "第二问",
          "最新提问不标断点（它每轮都在变）");
}

// ============================================================
//  默认方言（None）绝不发任何缓存专用参数
//
//  这是兼容性的底线。DeepSeek / GLM / Kimi 等自动缓存的服务不需要
//  这些字段，严格的网关收到会直接 400
//  "Unsupported parameter: prompt_cache_options"（实测如此）。
// ============================================================
void test_default_dialect_sends_no_cache_params()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_nd", "ok")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request;
    request.model = "deepseek-chat";
    request.instructions = "稳定前缀";
    // 默认 cacheDialect == None。即使把这些字段填上，也不该发出去
    request.promptCacheKey = "should-not-be-sent";
    request.promptCacheRetention = "should-not-be-sent";
    PromptCacheOptions options;
    request.promptCacheOptions = options;

    InputMessage u1; u1.role = "user"; u1.content = "第一问";
    u1.cacheBreakpoint = true;   // 标了断点也不该展开成块数组
    InputMessage a1; a1.role = "assistant"; a1.content = "第一答";
    InputMessage u2; u2.role = "user"; u2.content = "第二问";
    request.messages.push_back(u1);
    request.messages.push_back(a1);
    request.messages.push_back(u2);

    check(request.cacheDialect == CacheDialect::None, "方言默认是 None");

    ResponsesResult result = client.run(request);
    check(result.ok, "无缓存参数的请求正常返回");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    check(sent.ok, "请求体是合法 JSON");
    if (!sent.ok) return;

    check(sent.value.find("prompt_cache_options") == nullptr,
          "None 方言不发 prompt_cache_options");
    check(sent.value.find("prompt_cache_key") == nullptr,
          "None 方言不发 prompt_cache_key");
    check(sent.value.find("prompt_cache_retention") == nullptr,
          "None 方言不发 prompt_cache_retention");

    // 断点标记也必须被忽略：content 保持裸字符串，前缀字节不变
    const JsonValue* input = sent.value.find("input");
    check(input && input->is_array() && input->array_items().size() == 3u,
          "三条消息都进了 input");
    if (input && input->is_array() && input->array_items().size() == 3u) {
        const JsonValue* c0 = input->array_items()[0].find("content");
        check(c0 && c0->is_string() && c0->string() == "第一问",
              "None 方言下标了断点的消息仍是裸字符串");
    }

    // instructions（唯一跨方言通用的手段）必须照常发
    const JsonValue* instructions = sent.value.find("instructions");
    check(instructions && instructions->string() == "稳定前缀",
          "稳定前缀与方言无关，始终发送");
}

// ============================================================
//  缓存参数被拒 → 自动去参数重试
//
//  缓存是可选优化，不能因为网关不认某个字段就让整个对话失败。
// ============================================================
void test_cache_param_rejection_falls_back()
{
    // 第一次：400 说不支持 prompt_cache_options；第二次：成功
    JsonValue err = JsonValue::object();
    JsonValue errBody = JsonValue::object();
    errBody["message"] = "Unsupported parameter: prompt_cache_options";
    errBody["type"] = "invalid_request_error";
    err["error"] = std::move(errBody);

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(err, 400));
    transport->scriptedResponses.push_back(
        make_http_response(make_text_response("resp_fb", "降级后成功")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request = text_request();
    request.cacheDialect = CacheDialect::OpenAIExplicit;
    request.promptCacheKey = "k-fb";
    PromptCacheOptions options;
    request.promptCacheOptions = options;

    ResponsesResult result = client.run(request);
    check(result.ok, "缓存参数被拒后自动降级成功");
    check(result.outputText == "降级后成功", "拿到的是重试的结果");
    check(result.cacheParamsRejected, "标记了缓存参数被拒");
    check(transport->requests.size() == 2u, "总共发了两次请求");

    JsonParseResult first = parse_json(transport->requests[0].body);
    JsonParseResult second = parse_json(transport->requests[1].body);
    check(first.ok && first.value.find("prompt_cache_options") != nullptr,
          "第一次请求带缓存参数");
    check(second.ok && second.value.find("prompt_cache_options") == nullptr,
          "重试请求去掉了被拒的 prompt_cache_options");

    // 降级后 instructions 仍在 —— 前缀稳定不受影响
    check(second.ok && second.value.find("instructions") != nullptr,
          "降级不影响稳定前缀");
}

// ============================================================
//  逐级降级：不要一步退到"什么都不发"
//
//  网关可能只拒 prompt_cache_options 却接受断点。一刀切退到 None
//  会白丢那部分命中率，所以每级只摘掉被拒的那一层。
// ============================================================
void test_cache_fallback_is_stepwise()
{
    JsonValue err = JsonValue::object();
    JsonValue errBody = JsonValue::object();
    errBody["message"] = "Unsupported parameter: prompt_cache_options";
    errBody["type"] = "invalid_request_error";
    err["error"] = std::move(errBody);

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(err, 400));
    transport->scriptedResponses.push_back(
        make_http_response(make_text_response("resp_step", "第二级就成功")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request = text_request();
    request.cacheDialect = CacheDialect::OpenAIExplicit;
    request.promptCacheKey = "k-step";
    PromptCacheOptions options;
    request.promptCacheOptions = options;

    ResponsesResult result = client.run(request);
    check(result.ok, "第一级被拒后降到第二级成功");
    check(transport->requests.size() == 2u, "只退了一级，没有多余重试");
    check(result.effectiveCacheDialect == CacheDialect::OpenAIImplicit,
          "降到 OpenAIImplicit 而不是一步退到 None");

    JsonParseResult second = parse_json(transport->requests[1].body);
    check(second.ok, "重试请求是合法 JSON");
    if (!second.ok) return;
    check(second.value.find("prompt_cache_options") == nullptr,
          "摘掉了被拒的 prompt_cache_options");
    // 关键：key 和 retention 应该保留 —— 它们没被拒
    check(second.value.find("prompt_cache_key") != nullptr,
          "保留没被拒的 prompt_cache_key（别退太狠）");
    check(second.value.find("prompt_cache_retention") != nullptr,
          "降级后补上 retention，继续吃隐式缓存");
}

// 连续两级都被拒 → 最终退到 None，但不该无限重试
void test_cache_fallback_reaches_none()
{
    auto rejection = [](const char* field) {
        JsonValue err = JsonValue::object();
        JsonValue body = JsonValue::object();
        body["message"] = std::string("Unsupported parameter: ") + field;
        body["type"] = "invalid_request_error";
        err["error"] = std::move(body);
        return err;
    };

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(
        make_http_response(rejection("prompt_cache_options"), 400));
    transport->scriptedResponses.push_back(
        make_http_response(rejection("prompt_cache_key"), 400));
    transport->scriptedResponses.push_back(
        make_http_response(make_text_response("resp_none", "裸请求成功")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request = text_request();
    request.cacheDialect = CacheDialect::OpenAIExplicit;
    request.promptCacheKey = "k-none";
    PromptCacheOptions options;
    request.promptCacheOptions = options;

    ResponsesResult result = client.run(request);
    check(result.ok, "两级都被拒后退到 None 成功");
    check(result.effectiveCacheDialect == CacheDialect::None, "最终方言是 None");
    check(transport->requests.size() == 3u,
          "最多退两级（Explicit→Implicit→None），不无限重试");

    JsonParseResult last = parse_json(transport->requests[2].body);
    check(last.ok && last.value.find("prompt_cache_key") == nullptr,
          "最后一次不带任何缓存字段");
    check(last.ok && last.value.find("instructions") != nullptr,
          "降到底仍保留稳定前缀");
}

// AnthropicStyle 被拒后直接到 None（它没有中间级）
void test_anthropic_fallback_goes_straight_to_none()
{
    JsonValue err = JsonValue::object();
    JsonValue errBody = JsonValue::object();
    errBody["message"] = "Unsupported field: cache_control";
    errBody["type"] = "invalid_request_error";
    err["error"] = std::move(errBody);

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(err, 400));
    transport->scriptedResponses.push_back(
        make_http_response(make_text_response("resp_an_fb", "ok")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request;
    request.model = "qwen-max";
    request.cacheDialect = CacheDialect::AnthropicStyle;
    InputMessage u1; u1.role = "user"; u1.content = "第一问";
    u1.cacheBreakpoint = true;
    InputMessage u2; u2.role = "user"; u2.content = "第二问";
    request.messages.push_back(u1);
    request.messages.push_back(u2);

    ResponsesResult result = client.run(request);
    check(result.ok, "cache_control 被拒后降级成功");
    check(result.effectiveCacheDialect == CacheDialect::None,
          "AnthropicStyle 直接退到 None（无中间级）");
    check(transport->requests.size() == 2u, "只重试一次");

    JsonParseResult second = parse_json(transport->requests[1].body);
    const JsonValue* input = second.ok ? second.value.find("input") : nullptr;
    if (input && input->is_array() && input->array_items().size() == 2u) {
        const JsonValue* c0 = input->array_items()[0].find("content");
        check(c0 && c0->is_string(),
              "降级后 content 回到裸字符串，不再带 cache_control");
    }
}

// OpenAIImplicit：发 key/retention 但不发 options，也不展开断点
void test_openai_implicit_dialect()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_imp", "ok")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request;
    request.model = "gpt-4.1";
    request.cacheDialect = CacheDialect::OpenAIImplicit;
    request.promptCacheKey = "k-imp";
    request.promptCacheRetention = "in_memory";
    InputMessage u1; u1.role = "user"; u1.content = "第一问";
    u1.cacheBreakpoint = true;   // ≤5.5 不认断点，应被忽略
    InputMessage u2; u2.role = "user"; u2.content = "第二问";
    request.messages.push_back(u1);
    request.messages.push_back(u2);

    ResponsesResult result = client.run(request);
    check(result.ok, "OpenAIImplicit 请求正常返回");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    check(sent.ok, "请求体是合法 JSON");
    if (!sent.ok) return;
    check(sent.value.find("prompt_cache_key") != nullptr,
          "OpenAIImplicit 发 prompt_cache_key");
    check(sent.value.find("prompt_cache_retention") != nullptr,
          "OpenAIImplicit 发 prompt_cache_retention");
    check(sent.value.find("prompt_cache_options") == nullptr,
          "OpenAIImplicit 不发 5.6 专用的 prompt_cache_options");

    const JsonValue* input = sent.value.find("input");
    if (input && input->is_array() && input->array_items().size() == 2u) {
        const JsonValue* c0 = input->array_items()[0].find("content");
        check(c0 && c0->is_string(),
              "OpenAIImplicit 不展开断点（≤5.5 不认）");
    }
}

// 只有确实指向缓存字段的 400 才降级。把真正的请求错误当缓存问题
// 重试会掩盖真实原因
void test_unrelated_400_does_not_fall_back()
{
    JsonValue err = JsonValue::object();
    JsonValue errBody = JsonValue::object();
    errBody["message"] = "Invalid value for 'temperature': must be <= 2";
    errBody["type"] = "invalid_request_error";
    err["error"] = std::move(errBody);

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(err, 400));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request = text_request();
    request.cacheDialect = CacheDialect::OpenAIExplicit;
    PromptCacheOptions options;
    request.promptCacheOptions = options;

    ResponsesResult result = client.run(request);
    check(!result.ok, "与缓存无关的 400 照常失败");
    check(!result.cacheParamsRejected, "不误判成缓存问题");
    check(transport->requests.size() == 1u, "不做无谓的重试");
    check(result.error.message.find("temperature") != std::string::npos,
          "保留原始错误信息，不掩盖真实原因");
}

// Claude / Qwen 方言：cache_control 而不是 prompt_cache_breakpoint
void test_anthropic_style_dialect()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_an", "ok")));

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request;
    request.model = "claude-sonnet-5";
    request.cacheDialect = CacheDialect::AnthropicStyle;
    InputMessage u1; u1.role = "user"; u1.content = "第一问";
    u1.cacheBreakpoint = true;
    InputMessage u2; u2.role = "user"; u2.content = "第二问";
    request.messages.push_back(u1);
    request.messages.push_back(u2);

    ResponsesResult result = client.run(request);
    check(result.ok, "Anthropic 方言请求正常返回");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    const JsonValue* input = sent.ok ? sent.value.find("input") : nullptr;
    check(input && input->is_array() && input->array_items().size() == 2u,
          "两条消息都进了 input");
    if (!input || !input->is_array() || input->array_items().size() != 2u) return;

    const JsonValue* c0 = input->array_items()[0].find("content");
    check(c0 && c0->is_array(), "标断点的消息展开成块数组");
    if (c0 && c0->is_array() && c0->array_items().size() == 1u) {
        const JsonValue& block = c0->array_items()[0];
        const JsonValue* control = block.find("cache_control");
        check(control && control->is_object(), "块上挂 cache_control");
        if (control && control->is_object()) {
            const JsonValue* type = control->find("type");
            check(type && type->string() == "ephemeral", "cache_control.type=ephemeral");
        }
        check(block.find("prompt_cache_breakpoint") == nullptr,
              "Anthropic 方言不发 OpenAI 的断点字段");
    }
    // 顶层也不该出现 OpenAI 的缓存字段
    check(sent.ok && sent.value.find("prompt_cache_options") == nullptr,
          "Anthropic 方言不发 prompt_cache_options");
}

// ============================================================
//  各家命中字段都要能读出来
//
//  字段名和位置都不一样，漏一个就是那家的命中率恒显示 0。
// ============================================================
void test_cache_usage_fields_across_providers()
{
    struct Case
    {
        const char* label;
        const char* container;   // nullptr = 顶层
        const char* field;
        int64_t     expected;
    };

    // OpenAI Responses / Chat 兼容 / DeepSeek / Claude
    const Case cases[] = {
        { "OpenAI Responses: input_tokens_details.cached_tokens",
          "input_tokens_details", "cached_tokens", 512 },
        { "Chat 兼容(GLM/Kimi): prompt_tokens_details.cached_tokens",
          "prompt_tokens_details", "cached_tokens", 640 },
        { "DeepSeek: prompt_cache_hit_tokens",
          nullptr, "prompt_cache_hit_tokens", 768 },
        { "Claude: cache_read_input_tokens",
          nullptr, "cache_read_input_tokens", 896 },
    };

    for (size_t i = 0u; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        const Case& c = cases[i];

        // 从零搭一个 usage，只放这一家的字段，确认解析器能认出来
        JsonValue usage = JsonValue::object();
        usage["input_tokens"] = 2048;
        usage["output_tokens"] = 32;
        if (c.container) {
            JsonValue details = JsonValue::object();
            details[c.field] = c.expected;
            usage[c.container] = std::move(details);
        } else {
            usage[c.field] = c.expected;
        }

        JsonValue response = make_text_response("resp_u", "ok");
        response.object_items()["usage"] = std::move(usage);

        std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
        transport->scriptedResponses.push_back(make_http_response(response));
        std::shared_ptr<IHttpTransport> interfaceTransport = transport;
        ResponsesClient client(test_config(), interfaceTransport);

        ResponsesResult result = client.run(text_request());
        check(result.ok, c.label);
        check(result.usage.cachedInputTokens == c.expected, c.label);
    }

    // DeepSeek 缺 input_tokens 时用 hit+miss 兜分母，否则 UI 算不出命中率
    {
        JsonValue usage = JsonValue::object();
        usage["output_tokens"] = 16;
        usage["prompt_cache_hit_tokens"] = 900;
        usage["prompt_cache_miss_tokens"] = 100;

        JsonValue response = make_text_response("resp_ds", "ok");
        response.object_items()["usage"] = std::move(usage);

        std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
        transport->scriptedResponses.push_back(make_http_response(response));
        std::shared_ptr<IHttpTransport> interfaceTransport = transport;
        ResponsesClient client(test_config(), interfaceTransport);

        ResponsesResult result = client.run(text_request());
        check(result.usage.cachedInputTokens == 900, "DeepSeek 命中量读出");
        check(result.usage.inputTokens == 1000,
              "input_tokens 缺失时用 hit+miss 兜底（命中率分母）");
    }

    // 网关把同一个数字塞进新旧两个字段时不能相加翻倍
    {
        JsonValue details = JsonValue::object();
        details["cached_tokens"] = 500;
        JsonValue usage = JsonValue::object();
        usage["input_tokens"] = 1024;
        usage["output_tokens"] = 8;
        usage["input_tokens_details"] = details;
        usage["prompt_tokens_details"] = details;   // 重复上报
        usage["prompt_cache_hit_tokens"] = 500;     // 再重复一次

        JsonValue response = make_text_response("resp_dup", "ok");
        response.object_items()["usage"] = std::move(usage);

        std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
        transport->scriptedResponses.push_back(make_http_response(response));
        std::shared_ptr<IHttpTransport> interfaceTransport = transport;
        ResponsesClient client(test_config(), interfaceTransport);

        ResponsesResult result = client.run(text_request());
        check(result.usage.cachedInputTokens == 500,
              "多字段重复上报同一数字时取一次，不相加翻倍");
    }
}

// cache_write_tokens：排查"一直写、从不命中"时的关键证据
void test_cache_write_tokens_parsed()
{
    JsonValue response = make_text_response("resp_cw", "ok");
    JsonValue::Object& root = response.object_items();
    JsonValue::Object::iterator usageIt = root.find("usage");
    check(usageIt != root.end(), "构造的响应带 usage");
    if (usageIt == root.end()) return;

    JsonValue::Object& usage = usageIt->second.object_items();
    JsonValue::Object::iterator detailsIt = usage.find("input_tokens_details");
    check(detailsIt != usage.end(), "usage 带 input_tokens_details");
    if (detailsIt == usage.end()) return;
    detailsIt->second["cache_write_tokens"] = 1408;

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(response));
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesResult result = client.run(text_request());
    check(result.ok, "响应解析成功");
    check(result.usage.cacheWriteTokens == 1408,
          "cache_write_tokens 从 input_tokens_details 读出");
}

void test_tool_loop()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_function_call_response()));
    transport->scriptedResponses.push_back(make_http_response(make_text_response("resp_tool_2", "tool complete", 2, 5)));

    ToolRegistry registry;
    FunctionTool definition;
    definition.name = "echo";
    definition.description = "Returns its input.";
    definition.parameters = JsonValue::object();
    definition.parameters["type"] = "object";

    std::string registrationError;
    const bool registered = registry.register_tool(
        definition,
        [](const ToolCallContext& context) -> ToolResult {
            const JsonValue* value = context.arguments.find("value");
            JsonValue output = JsonValue::object();
            output["echo"] = value ? value->string() : std::string();
            return ToolResult::json_result(output);
        },
        &registrationError);
    check(registered && registrationError.empty(), "function tool registers");

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);
    ResponsesResult result = client.run(text_request(), &registry);
    check(result.ok && result.outputText == "tool complete", "tool loop returns the follow-up response");
    check(result.toolRounds == 1, "tool loop records one round");
    check(result.aggregateUsage.available && result.aggregateUsage.totalTokens == 11,
          "tool loop aggregates token usage");
    check(transport->requests.size() == 2u, "tool call makes a follow-up request");

    JsonParseResult firstRequest = parse_json(transport->requests[0].body);
    const JsonValue* tools = firstRequest.ok ? firstRequest.value.find("tools") : nullptr;
    check(tools && tools->is_array() && tools->array_items().size() == 1u,
          "registry definitions are attached to the initial request");

    JsonParseResult followup = parse_json(transport->requests[1].body);
    const JsonValue* followupModel = followup.ok ? followup.value.find("model") : nullptr;
    const JsonValue* previous = followup.ok ? followup.value.find("previous_response_id") : nullptr;
    const JsonValue* input = followup.ok ? followup.value.find("input") : nullptr;
    check(followupModel && followupModel->string() == "test-model",
          "tool follow-up retains the selected model");
    check(previous && previous->string() == "resp_tool_1", "follow-up points at the prior response");
    check(input && input->is_array() && input->array_items().size() == 1u,
          "follow-up includes one tool output");
    if (input && input->is_array() && input->array_items().size() == 1u) {
        const JsonValue* output = input->array_items()[0].find("output");
        check(output && output->string() == "{\"echo\":\"hello\"}",
              "tool JSON output is sent as function_call_output text");
    }
}

void test_tool_loop_replays_context_for_stateless_gateway()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_function_call_response()));
    transport->scriptedResponses.push_back(make_http_response(
        make_api_error_response("No tool call found for tool output with call_id call_1."), 400));
    transport->scriptedResponses.push_back(make_http_response(
        make_text_response("resp_tool_manual", "manual tool complete", 2, 5)));

    ToolRegistry registry;
    FunctionTool definition;
    definition.name = "echo";
    definition.description = "Returns its input.";
    definition.parameters = JsonValue::object();
    definition.parameters["type"] = "object";

    int handlerCalls = 0;
    std::string registrationError;
    const bool registered = registry.register_tool(
        definition,
        [&handlerCalls](const ToolCallContext& context) -> ToolResult {
            ++handlerCalls;
            const JsonValue* value = context.arguments.find("value");
            JsonValue output = JsonValue::object();
            output["echo"] = value ? value->string() : std::string();
            return ToolResult::json_result(output);
        },
        &registrationError);
    check(registered && registrationError.empty(), "stateless fallback tool registers");

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);
    ResponsesResult result = client.run(text_request(), &registry);
    check(result.ok && result.outputText == "manual tool complete",
          "tool loop retries with replayed context for stateless gateways");
    check(result.toolRounds == 1, "manual fallback remains in the original tool round");
    check(handlerCalls == 1, "manual fallback does not execute the local tool twice");
    check(transport->requests.size() == 3u,
          "tool loop makes one stateful request and one manual fallback request");

    JsonParseResult fallback = transport->requests.size() >= 3u
        ? parse_json(transport->requests[2].body) : JsonParseResult();
    const JsonValue* model = fallback.ok ? fallback.value.find("model") : nullptr;
    const JsonValue* previous = fallback.ok ? fallback.value.find("previous_response_id") : nullptr;
    const JsonValue* input = fallback.ok ? fallback.value.find("input") : nullptr;
    const JsonValue* tools = fallback.ok ? fallback.value.find("tools") : nullptr;
    check(model && model->string() == "test-model", "manual fallback retains the selected model");
    check(!previous, "manual fallback does not rely on previous_response_id");
    check(tools && tools->is_array() && tools->array_items().size() == 1u,
          "manual fallback retains tool definitions");
    check(input && input->is_array() && input->array_items().size() == 3u,
          "manual fallback contains the user input, function call, and tool output");
    if (input && input->is_array() && input->array_items().size() == 3u) {
        const JsonValue::Array& items = input->array_items();
        const JsonValue* role = items[0].find("role");
        const JsonValue* content = items[0].find("content");
        const JsonValue* callType = items[1].find("type");
        const JsonValue* callId = items[1].find("call_id");
        const JsonValue* outputType = items[2].find("type");
        const JsonValue* outputCallId = items[2].find("call_id");
        check(role && role->string() == "user" && content && content->string() == "Say hello.",
              "manual fallback converts string input into a user message");
        check(callType && callType->string() == "function_call"
              && callId && callId->string() == "call_1",
              "manual fallback preserves the original function call and call id");
        check(outputType && outputType->string() == "function_call_output"
              && outputCallId && outputCallId->string() == "call_1",
              "manual fallback preserves the matching tool output call id");
    }
}

void test_tool_loop_replays_context_for_previous_response_id_rejection()
{
    ApiError genericInvalidArgument;
    genericInvalidArgument.httpStatus = 400;
    genericInvalidArgument.message = "Request contains an invalid argument.";
    check(detail::is_missing_tool_call_state(genericInvalidArgument),
          "generic invalid-argument tool follow-up is eligible for manual replay");

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_function_call_response()));
    transport->scriptedResponses.push_back(make_http_response(
        make_api_error_response("previous_response_id is only supported on Responses WebSocket v2."), 400));
    transport->scriptedResponses.push_back(make_http_response(
        make_text_response("resp_tool_previous_id", "manual replay complete", 2, 5)));

    ToolRegistry registry;
    FunctionTool definition;
    definition.name = "echo";
    definition.description = "Echo input";
    definition.parameters = JsonValue::object();
    int handlerCalls = 0;
    std::string registrationError;
    bool registered = registry.register_tool(definition,
        [&handlerCalls](const ToolCallContext&) {
            ++handlerCalls;
            return ToolResult::json_result("{\"echo\":\"hello\"}");
        },
        &registrationError);
    check(registered && registrationError.empty(), "previous_response_id fallback tool registers");

    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);
    ResponsesResult result = client.run(text_request(), &registry);
    check(result.ok && result.outputText == "manual replay complete",
          "previous_response_id rejection retries with replayed context");
    check(handlerCalls == 1, "previous_response_id fallback does not execute the tool twice");
    check(transport->requests.size() == 3u,
          "previous_response_id rejection makes one manual fallback request");
    if (transport->requests.size() >= 3u) {
        JsonParseResult fallback = parse_json(transport->requests[2].body);
        const JsonValue* previous = fallback.ok
            ? fallback.value.find("previous_response_id") : nullptr;
        check(!previous, "previous_response_id fallback removes the unsupported state field");
    }
}

void test_tool_call_limit_is_cumulative()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    // Three consecutive one-call responses must stop before the third local
    // execution when the test limit is two. This catches a rounds-only limit.
    transport->scriptedResponses.push_back(make_http_response(make_function_call_response()));
    transport->scriptedResponses.push_back(make_http_response(make_function_call_response()));
    transport->scriptedResponses.push_back(make_http_response(make_function_call_response()));

    ToolRegistry registry;
    FunctionTool definition;
    definition.name = "echo";
    definition.description = "Echo input";
    definition.parameters = JsonValue::object();
    int handlerCalls = 0;
    std::string registrationError;
    bool registered = registry.register_tool(definition,
        [&handlerCalls](const ToolCallContext&) {
            ++handlerCalls;
            return ToolResult::json_result("{\"echo\":\"hello\"}");
        },
        &registrationError);
    check(registered && registrationError.empty(), "tool limit test tool registers");

    ClientConfig config = test_config();
    config.maxToolCalls = 2;
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(config, interfaceTransport);
    ResponsesResult result = client.run(text_request(), &registry);
    check(!result.ok && result.error.code == "max_tool_calls_exceeded",
          "cumulative tool calls stop at the configured limit");
    check(handlerCalls == 2, "tool limit never executes a third call");
    check(transport->requests.size() == 3u,
          "tool limit stops before sending a follow-up for the excess call");

    ClientConfig oversized = test_config();
    oversized.maxToolCalls = 99;
    ResponsesClient cappedClient(oversized, interfaceTransport);
    check(cappedClient.config().maxToolCalls == 12,
          "tool-call ceiling cannot exceed twelve calls");
}

void test_streaming()
{
    std::shared_ptr<StreamingMockTransport> transport = std::make_shared<StreamingMockTransport>();
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    int callbackCount = 0;
    ResponsesResult result = client.run_streaming(
        text_request(),
        [&callbackCount](const StreamEvent&) -> bool {
            ++callbackCount;
            return true;
        });

    check(result.ok && result.outputText == "hello", "streaming response combines completed output");
    check(callbackCount == 3, "streaming callback receives delta and completed events");
    check(transport->requests.size() == 1u, "streaming request reaches the transport once");

    JsonParseResult request = parse_json(transport->requests[0].body);
    const JsonValue* stream = request.ok ? request.value.find("stream") : nullptr;
    check(stream && stream->boolean(), "streaming request sets stream=true");
}

// ============================================================
//  思考过程（reasoning summary）
//
//  钉三件事：
//   1. 只设 effort 不设 summary 时**不发** summary 字段；设了才发
//      （服务端默认不回思考内容，这是"看不到思考过程"的头号原因）
//   2. 思考增量累进 reasoningText，**不能**混进 outputText ——
//      混了就会被当成回复写进对话历史，下一轮前缀就脏了
//   3. 非流式响应里 type="reasoning" 的 output item 能解析出摘要
// ============================================================
class ReasoningStreamMock : public IHttpTransport
{
public:
    std::vector<HttpRequest> requests;

    HttpResponse send(const HttpRequest& request) override
    {
        requests.push_back(request);
        HttpResponse response;
        response.error = "reasoning test must use send_stream";
        return response;
    }

    HttpResponse send_stream(const HttpRequest& request, const HttpChunkCallback& callback) override
    {
        requests.push_back(request);

        JsonValue responseObject = make_text_response("resp_reason_1", "答案");
        JsonValue completed = JsonValue::object();
        completed["type"] = "response.completed";
        completed["response"] = std::move(responseObject);

        // 思考增量先到，正文增量随后 —— 真实顺序就是这样
        const std::string body =
            "event: response.reasoning_summary_text.delta\r\n"
            "data: {\"type\":\"response.reasoning_summary_text.delta\",\"delta\":\"先想\"}\r\n\r\n"
            "event: response.reasoning_summary_text.delta\r\n"
            "data: {\"type\":\"response.reasoning_summary_text.delta\",\"delta\":\"一下\"}\r\n\r\n"
            "event: response.output_text.delta\r\n"
            "data: {\"type\":\"response.output_text.delta\",\"delta\":\"答案\"}\r\n\r\n"
            "event: response.completed\r\n"
            "data: " + completed.stringify();

        if (!callback(body)) {
            HttpResponse cancelled;
            cancelled.error = "stream callback cancelled";
            return cancelled;
        }

        HttpResponse response;
        response.transportOk = true;
        response.statusCode = 200;
        return response;
    }
};

void test_reasoning_summary_not_sent_by_default()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("r1", "ok")));
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request = text_request();
    request.reasoningEffort = "high";   // 只设强度，不要摘要

    ResponsesResult result = client.run(request);
    check(result.ok, "只设 effort 的请求正常返回");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    const JsonValue* reasoning = sent.ok ? sent.value.find("reasoning") : nullptr;
    check(reasoning && reasoning->is_object(), "effort 落进 reasoning 对象");
    check(reasoning && reasoning->find("effort") != nullptr, "effort 字段存在");
    check(reasoning && reasoning->find("summary") == nullptr,
          "没请求摘要就不发 summary 字段");
}

void test_reasoning_summary_is_sent_when_requested()
{
    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(make_http_response(make_text_response("r2", "ok")));
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    ResponsesRequest request = text_request();
    request.reasoningSummary = "auto";   // 只设摘要，不设强度也应成立

    ResponsesResult result = client.run(request);
    check(result.ok, "只设 summary 的请求正常返回");

    JsonParseResult sent = parse_json(transport->requests[0].body);
    const JsonValue* reasoning = sent.ok ? sent.value.find("reasoning") : nullptr;
    const JsonValue* summary = reasoning ? reasoning->find("summary") : nullptr;
    check(summary && summary->is_string() && summary->string() == "auto",
          "summary=auto 落进请求体");
    check(reasoning && reasoning->find("effort") == nullptr,
          "没设 effort 就不发 effort 字段");

    ResponsesRequest bad = text_request();
    bad.reasoningSummary = "verbose";   // 不是合法档位
    check(!bad.validate().empty(), "非法 reasoningSummary 被 validate 拦下");
}

void test_reasoning_stream_stays_out_of_output_text()
{
    std::shared_ptr<ReasoningStreamMock> transport = std::make_shared<ReasoningStreamMock>();
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport);

    std::string streamedReasoning;
    ResponsesRequest request = text_request();
    request.reasoningSummary = "auto";
    ResponsesResult result = client.run_streaming(request,
        [&streamedReasoning](const StreamEvent& event) -> bool {
            if (event.dataValid && event.type == "response.reasoning_summary_text.delta") {
                streamedReasoning += detail::json_string_field(event.data, "delta");
            }
            return true;
        });

    check(result.ok, "带思考流的请求成功");
    check(result.reasoningText == "先想一下", "思考增量累积进 reasoningText");
    check(result.outputText == "答案", "正文只含回复，不含思考内容");
    check(streamedReasoning == "先想一下", "调用方能逐块收到思考增量");
}

void test_reasoning_parsed_from_output_items()
{
    // 非流式：type="reasoning" 的 output item，摘要在 summary 数组里
    JsonValue summaryBlock = JsonValue::object();
    summaryBlock["type"] = "summary_text";
    summaryBlock["text"] = "第一段思考";
    JsonValue summaryBlock2 = JsonValue::object();
    summaryBlock2["type"] = "summary_text";
    summaryBlock2["text"] = "第二段思考";
    JsonValue summary = JsonValue::array();
    summary.push_back(std::move(summaryBlock));
    summary.push_back(std::move(summaryBlock2));

    JsonValue reasoningItem = JsonValue::object();
    reasoningItem["type"] = "reasoning";
    reasoningItem["summary"] = std::move(summary);

    // find() 是 const 的，拿不到可写指针；直接照 make_text_response 的
    // 结构自己拼一份，把 reasoning item 排在 message 之前（真实响应里
    // 思考先于回复）
    JsonValue content = JsonValue::array();
    JsonValue outputText = JsonValue::object();
    outputText["type"] = "output_text";
    outputText["text"] = "最终答案";
    content.push_back(std::move(outputText));

    JsonValue message = JsonValue::object();
    message["type"] = "message";
    message["role"] = "assistant";
    message["content"] = std::move(content);

    JsonValue output = JsonValue::array();
    output.push_back(std::move(reasoningItem));
    output.push_back(std::move(message));

    JsonValue response = JsonValue::object();
    response["id"] = "resp_reason_2";
    response["status"] = "completed";
    response["model"] = "test-model";
    response["output"] = std::move(output);

    ResponsesResult parsed = detail::parse_responses_object(response, 200);
    check(parsed.ok, "含 reasoning item 的响应解析成功");
    check(parsed.reasoningText == "第一段思考\n第二段思考",
          "多段摘要用换行拼接进 reasoningText");
    check(parsed.outputText == "最终答案", "reasoning item 不污染 outputText");
}

void test_hosted_web_search()
{
    ResponsesRequest request = text_request();
    JsonValue webSearch = JsonValue::object();
    webSearch["type"] = "web_search";
    request.hostedTools.push_back(std::move(webSearch));
    request.toolChoice = "required";

    check(request.validate().empty(), "托管网页检索工具通过请求校验");
    JsonValue body = request.to_json();
    const JsonValue* tools = body.find("tools");
    check(tools && tools->is_array() && tools->array_items().size() == 1u,
          "网页检索工具被写入 tools 数组");
    if (tools && tools->is_array() && !tools->array_items().empty()) {
        const JsonValue* type = tools->array_items()[0].find("type");
        check(type && type->is_string() && type->string() == "web_search",
              "托管工具保留 web_search 类型");
    }
    const JsonValue* choice = body.find("tool_choice");
    check(choice && choice->is_string() && choice->string() == "required",
          "检索请求强制模型调用工具");

    std::shared_ptr<MockTransport> transport = std::make_shared<MockTransport>();
    transport->scriptedResponses.push_back(
        make_http_response(make_text_response("resp_search_1", "first")));
    transport->scriptedResponses.push_back(
        make_http_response(make_text_response("resp_search_2", "second")));
    ResponseCache cache;
    std::shared_ptr<IHttpTransport> interfaceTransport = transport;
    ResponsesClient client(test_config(), interfaceTransport, &cache);
    ResponsesResult first = client.run(request);
    ResponsesResult second = client.run(request);
    check(first.ok && second.ok, "带网页检索工具的请求可正常完成");
    check(first.cacheDisposition == CacheDisposition::Bypass
              && second.cacheDisposition == CacheDisposition::Bypass,
          "带托管工具的请求不会走本地响应缓存");
    check(transport->requests.size() == 2u,
          "连续检索请求都会到达服务端而不是复用旧资料");

    JsonValue citation = JsonValue::object();
    citation["type"] = "url_citation";
    citation["title"] = "Military History Source";
    citation["url"] = "https://example.test/history";
    citation["start_index"] = 3;
    citation["end_index"] = 8;
    JsonValue duplicate = citation;
    duplicate["title"] = "Duplicate title";
    JsonValue annotations = JsonValue::array();
    annotations.push_back(std::move(citation));
    annotations.push_back(std::move(duplicate));

    JsonValue outputText = JsonValue::object();
    outputText["type"] = "output_text";
    outputText["text"] = "参考资料正文";
    outputText["annotations"] = std::move(annotations);
    JsonValue content = JsonValue::array();
    content.push_back(std::move(outputText));
    JsonValue message = JsonValue::object();
    message["type"] = "message";
    message["role"] = "assistant";
    message["content"] = std::move(content);
    JsonValue webSearchCall = JsonValue::object();
    webSearchCall["type"] = "web_search_call";
    JsonValue output = JsonValue::array();
    output.push_back(std::move(webSearchCall));
    output.push_back(std::move(message));
    JsonValue response = JsonValue::object();
    response["id"] = "resp_web_search";
    response["status"] = "completed";
    response["model"] = "test-model";
    response["output"] = std::move(output);
    response["usage"] = make_usage(5, 3);

    ResponsesResult parsed = detail::parse_responses_object(response, 200);
    check(parsed.ok && parsed.usedWebSearch,
          "响应中的 web_search_call 会标记实际发生过检索");
    check(parsed.citations.size() == 1u
              && parsed.citations[0].title == "Military History Source"
              && parsed.citations[0].url == "https://example.test/history",
          "输出注释中的 URL 引用会被解析并按链接去重");
}

} // namespace

int main()
{
    test_json_and_estimate();
    test_non_streaming_cache();
    test_cache_key_uses_current_message();
    test_prompt_cache_fields_are_sent();
    test_default_dialect_sends_no_cache_params();
    test_cache_param_rejection_falls_back();
    test_cache_fallback_is_stepwise();
    test_cache_fallback_reaches_none();
    test_anthropic_fallback_goes_straight_to_none();
    test_openai_implicit_dialect();
    test_unrelated_400_does_not_fall_back();
    test_anthropic_style_dialect();
    test_cache_usage_fields_across_providers();
    test_explicit_cache_breakpoint_serialization();
    test_cache_write_tokens_parsed();
    test_stable_prefix_serialization();
    test_history_window_is_block_evicted();
    test_reasoning_summary_not_sent_by_default();
    test_reasoning_summary_is_sent_when_requested();
    test_reasoning_stream_stays_out_of_output_text();
    test_reasoning_parsed_from_output_items();
    test_hosted_web_search();
    test_tool_loop();
    test_tool_loop_replays_context_for_stateless_gateway();
    test_tool_loop_replays_context_for_previous_response_id_rejection();
    test_tool_call_limit_is_cumulative();
    test_streaming();

    if (g_failures != 0) {
        std::cerr << g_failures << " OpenAI Responses test(s) failed\n";
        return 1;
    }
    std::cout << "OpenAI Responses tests passed\n";
    return 0;
}
