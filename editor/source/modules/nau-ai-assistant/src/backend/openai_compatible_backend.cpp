// openai_compatible_backend.cpp
//
// Copyright © 2026 N-GINN LLC. All rights reserved.

#include "openai_compatible_backend.hpp"

#include "backend/request_builder.hpp"
#include "backend/sse_parser.hpp"

#include <curl/curl.h>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509_vfy.h>
#endif

#include <map>
#include <sstream>


namespace
{
    const char* contentTypeHeader = "Content-Type: application/json";


#ifdef _WIN32
    // Loads the Windows system ROOT certificate store into the OpenSSL context,
    // so TLS verification uses the OS certificate store instead of a bundled
    // CA file.
    CURLcode loadWindowsCaStore(CURL* curl, void* sslctx, void* userdata)
    {
        (void)curl;
        (void)userdata;

        SSL_CTX* ctx = static_cast<SSL_CTX*>(sslctx);
        X509_STORE* store = SSL_CTX_get_cert_store(ctx);
        if (store == nullptr) {
            return CURLE_OK;
        }

        HCERTSTORE hStore = CertOpenSystemStoreW(0, L"ROOT");
        if (hStore == nullptr) {
            return CURLE_OK;  // Fall back to libcurl's default verification.
        }

        PCCERT_CONTEXT certContext = nullptr;
        while ((certContext = CertEnumCertificatesInStore(hStore, certContext)) != nullptr) {
            const unsigned char* encoded = certContext->pbCertEncoded;
            X509* x509 = d2i_X509(nullptr, &encoded, certContext->cbCertEncoded);
            if (x509 != nullptr) {
                X509_STORE_add_cert(store, x509);
                X509_free(x509);
            }
        }

        CertCloseStore(hStore, 0);
        return CURLE_OK;
    }
#endif


    struct ToolCallAccumulator
    {
        std::string id;
        std::string name;
        std::string arguments;
    };


    struct StreamContext
    {
        std::function<void(const AgentEvent&)> onEvent;
        std::shared_ptr<std::atomic<bool>> cancelled;
        SseParser parser;
        std::string rawBody;
        std::map<int, ToolCallAccumulator> toolCalls;
        bool terminalEmitted = false;
    };


    std::string appendPath(const std::string& baseUrl)
    {
        std::string url = baseUrl;
        while (!url.empty() && url.back() == '/') {
            url.pop_back();
        }
        return url + "/chat/completions";
    }


    void emitEvent(StreamContext& ctx, AgentEvent event)
    {
        if (event.type == AgentEvent::Type::MessageComplete ||
            event.type == AgentEvent::Type::Error ||
            event.type == AgentEvent::Type::ToolCallRequest) {
            ctx.terminalEmitted = true;
        }
        if (ctx.onEvent) {
            ctx.onEvent(event);
        }
    }


    std::vector<ToolCall> takeToolCalls(StreamContext& ctx)
    {
        std::vector<ToolCall> result;
        result.reserve(ctx.toolCalls.size());
        for (auto& [index, acc] : ctx.toolCalls) {
            ToolCall call;
            call.id = acc.id;
            call.name = acc.name;
            call.argumentsJson = acc.arguments;
            result.push_back(std::move(call));
        }
        ctx.toolCalls.clear();
        return result;
    }


    void handleSsePayload(const std::string& payload, StreamContext& ctx)
    {
        if (payload == "[DONE]") {
            // The stream is over. If the model requested tool calls, the
            // ToolCallRequest was already emitted as the turn's terminal event
            // and the conversation continues after tool execution, so do not
            // emit a spurious MessageComplete.
            if (!ctx.terminalEmitted) {
                AgentEvent event;
                event.type = AgentEvent::Type::MessageComplete;
                emitEvent(ctx, std::move(event));
            }
            return;
        }

        QJsonParseError parseError;
        const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(payload), &parseError);
        if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
            AgentEvent event;
            event.type = AgentEvent::Type::Error;
            event.errorMessage = "Failed to parse stream chunk: " + parseError.errorString().toStdString();
            emitEvent(ctx, std::move(event));
            return;
        }

        const QJsonObject root = doc.object();
        const QJsonArray choices = root.value("choices").toArray();
        if (choices.isEmpty()) {
            return;
        }

        const QJsonObject choice = choices.first().toObject();
        const QJsonObject delta = choice.value("delta").toObject();

        if (delta.contains("content") && delta.value("content").isString()) {
            AgentEvent event;
            event.type = AgentEvent::Type::TokenDelta;
            event.text = delta.value("content").toString().toStdString();
            if (!event.text.empty()) {
                emitEvent(ctx, std::move(event));
            }
        }

        if (delta.contains("tool_calls") && delta.value("tool_calls").isArray()) {
            const QJsonArray toolCalls = delta.value("tool_calls").toArray();
            for (const auto& value : toolCalls) {
                const QJsonObject toolCallObj = value.toObject();
                const int index = toolCallObj.value("index").toInt();
                ToolCallAccumulator& acc = ctx.toolCalls[index];
                if (toolCallObj.contains("id") && toolCallObj.value("id").isString()) {
                    acc.id = toolCallObj.value("id").toString().toStdString();
                }
                const QJsonObject function = toolCallObj.value("function").toObject();
                if (function.contains("name") && function.value("name").isString()) {
                    acc.name = function.value("name").toString().toStdString();
                }
                if (function.contains("arguments") && function.value("arguments").isString()) {
                    acc.arguments += function.value("arguments").toString().toStdString();
                }
            }
        }

        const QString finishReason = choice.value("finish_reason").toString();
        if (finishReason == "tool_calls") {
            AgentEvent event;
            event.type = AgentEvent::Type::ToolCallRequest;
            event.toolCalls = takeToolCalls(ctx);
            emitEvent(ctx, std::move(event));
        } else if (finishReason == "stop") {
            AgentEvent event;
            event.type = AgentEvent::Type::MessageComplete;
            emitEvent(ctx, std::move(event));
        }
    }


    size_t writeCallback(char* ptr, size_t size, size_t nmemb, void* userData)
    {
        StreamContext* ctx = static_cast<StreamContext*>(userData);
        const size_t bytes = size * nmemb;

        if (ctx->cancelled && ctx->cancelled->load()) {
            return 0;
        }

        ctx->rawBody.append(ptr, bytes);

        const auto events = ctx->parser.feed(std::string(ptr, bytes));
        for (const auto& payload : events) {
            handleSsePayload(payload, *ctx);
        }

        return bytes;
    }


    std::string buildMessagesJson(const AgentHistory& history)
    {
        QJsonArray messages;
        for (const auto& message : history) {
            QJsonObject obj;
            switch (message.role) {
                case AgentMessage::Role::System:
                    obj["role"] = "system";
                    obj["content"] = QString::fromStdString(message.content);
                    break;
                case AgentMessage::Role::User:
                    obj["role"] = "user";
                    obj["content"] = QString::fromStdString(message.content);
                    break;
                case AgentMessage::Role::Assistant:
                    obj["role"] = "assistant";
                    obj["content"] = QString::fromStdString(message.content);
                    if (!message.toolCallsJson.empty()) {
                        QJsonArray toolCalls;
                        for (const auto& rawCall : message.toolCallsJson) {
                            const QJsonDocument callDoc = QJsonDocument::fromJson(QByteArray::fromStdString(rawCall));
                            if (callDoc.isObject()) {
                                toolCalls.append(callDoc.object());
                            }
                        }
                        if (!toolCalls.isEmpty()) {
                            obj["tool_calls"] = toolCalls;
                        }
                    }
                    break;
                case AgentMessage::Role::Tool:
                    obj["role"] = "tool";
                    obj["tool_call_id"] = QString::fromStdString(message.toolCallId);
                    obj["content"] = QString::fromStdString(message.content);
                    break;
            }
            messages.append(obj);
        }

        return QString::fromUtf8(QJsonDocument(messages).toJson(QJsonDocument::Compact)).toStdString();
    }


    std::string buildToolsJson(const std::vector<ToolDefinition>& tools)
    {
        QJsonArray toolsArray;
        for (const auto& tool : tools) {
            const QJsonDocument schemaDoc = QJsonDocument::fromJson(QByteArray::fromStdString(tool.parametersJsonSchema));
            QJsonObject function;
            function["name"] = QString::fromStdString(tool.name);
            function["description"] = QString::fromStdString(tool.description);
            function["parameters"] = schemaDoc.isObject() ? schemaDoc.object() : QJsonObject();

            QJsonObject toolObj;
            toolObj["type"] = "function";
            toolObj["function"] = function;
            toolsArray.append(toolObj);
        }

        return QString::fromUtf8(QJsonDocument(toolsArray).toJson(QJsonDocument::Compact)).toStdString();
    }


    std::string buildRequestBody(const std::string& model,
                                 double temperature,
                                 const AgentHistory& history,
                                 const std::vector<ToolDefinition>& tools)
    {
        QJsonObject body;
        body["model"] = QString::fromStdString(model);
        body["messages"] = QJsonDocument::fromJson(QByteArray::fromStdString(buildMessagesJson(history))).array();
        body["stream"] = true;
        body["temperature"] = temperature;

        if (!tools.empty()) {
            body["tools"] = QJsonDocument::fromJson(QByteArray::fromStdString(buildToolsJson(tools))).array();
        }

        return QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact)).toStdString();
    }
}  // namespace


// ** OpenAiCompatibleBackend

OpenAiCompatibleBackend::OpenAiCompatibleBackend(AgentBackendConfig config)
    : m_config(std::move(config))
{
}

OpenAiCompatibleBackend::~OpenAiCompatibleBackend()
{
    cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }
}

void OpenAiCompatibleBackend::setConfig(const AgentBackendConfig& config)
{
    std::lock_guard<std::mutex> lock(m_configMutex);
    m_config = config;
}

AgentBackendConfig OpenAiCompatibleBackend::config() const
{
    std::lock_guard<std::mutex> lock(m_configMutex);
    return m_config;
}

void OpenAiCompatibleBackend::sendTurn(const AgentHistory& history,
                                       const std::vector<ToolDefinition>& tools,
                                       std::function<void(const AgentEvent&)> onEvent)
{
    cancel();
    if (m_thread.joinable()) {
        m_thread.join();
    }

    m_cancelled = std::make_shared<std::atomic<bool>>(false);

    AgentBackendConfig config;
    {
        std::lock_guard<std::mutex> lock(m_configMutex);
        config = m_config;
    }

    m_thread = std::thread(&OpenAiCompatibleBackend::runRequest, this,
                           history, tools, std::move(onEvent), m_cancelled);
}

void OpenAiCompatibleBackend::cancel()
{
    if (m_cancelled) {
        m_cancelled->store(true);
    }
}

void OpenAiCompatibleBackend::runRequest(AgentHistory history,
                                         std::vector<ToolDefinition> tools,
                                         std::function<void(const AgentEvent&)> onEvent,
                                         std::shared_ptr<std::atomic<bool>> cancelled)
{
    AgentBackendConfig config;
    {
        std::lock_guard<std::mutex> lock(m_configMutex);
        config = m_config;
    }

    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        AgentEvent event;
        event.type = AgentEvent::Type::Error;
        event.errorMessage = "Failed to initialize libcurl.";
        onEvent(event);
        return;
    }

    StreamContext ctx;
    ctx.onEvent = onEvent;
    ctx.cancelled = cancelled;

    const std::string url = appendPath(config.baseUrl);
    const std::string body = buildRequestBody(config.model, config.temperature, history, tools);
    const std::string auth = buildAuthorizationHeader(config);

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, contentTypeHeader);
    if (!auth.empty()) {
        headers = curl_slist_append(headers, auth.c_str());
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, body.c_str());
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, static_cast<long>(body.size()));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, static_cast<long>(config.timeoutSeconds));
#ifdef _WIN32
    curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, loadWindowsCaStore);
#endif

    const CURLcode performResult = curl_easy_perform(curl);

    long responseCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);

    const bool cancelledByUser = cancelled && cancelled->load();

    if (!ctx.terminalEmitted) {
        if (cancelledByUser) {
            // The user interrupted the stream. Keep the partial output and finish quietly.
            AgentEvent event;
            event.type = AgentEvent::Type::MessageComplete;
            emitEvent(ctx, std::move(event));
        } else if (performResult != CURLE_OK) {
            AgentEvent event;
            event.type = AgentEvent::Type::Error;
            event.errorMessage = std::string("Network error: ") + curl_easy_strerror(performResult);
            emitEvent(ctx, std::move(event));
        } else if (!ctx.rawBody.empty() && ctx.rawBody.front() == '{') {
            // The server returned a plain (non-SSE) JSON body.
            const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(ctx.rawBody));
            if (doc.isObject()) {
                const QJsonObject root = doc.object();
                if (root.contains("error")) {
                    const QJsonObject errorObj = root.value("error").toObject();
                    const QString errorMessage = errorObj.value("message").toString();
                    const QString errorType = errorObj.value("type").toString();
                    AgentEvent event;
                    event.type = AgentEvent::Type::Error;
                    event.errorMessage = "API error (HTTP " + std::to_string(responseCode) + ")"
                        + (errorType.isEmpty() ? QString() : QStringLiteral(" [%1]").arg(errorType)).toStdString()
                        + ": " + (errorMessage.isEmpty() ? QString(QJsonDocument(errorObj).toJson(QJsonDocument::Compact)) : errorMessage).toStdString();
                    emitEvent(ctx, std::move(event));
                } else {
                    const QJsonObject choice = root.value("choices").toArray().first().toObject();
                    AgentEvent deltaEvent;
                    deltaEvent.type = AgentEvent::Type::TokenDelta;
                    deltaEvent.text = choice.value("message").toObject().value("content").toString().toStdString();
                    onEvent(deltaEvent);

                    AgentEvent completeEvent;
                    completeEvent.type = AgentEvent::Type::MessageComplete;
                    emitEvent(ctx, std::move(completeEvent));
                }
            } else {
                AgentEvent event;
                event.type = AgentEvent::Type::Error;
                event.errorMessage = "Unexpected response from the API (HTTP " + std::to_string(responseCode) + ").";
                emitEvent(ctx, std::move(event));
            }
        } else {
            // No parseable body: include the HTTP code and a body snippet.
            const std::string snippet = ctx.rawBody.empty()
                ? std::string()
                : ctx.rawBody.substr(0, std::min<size_t>(ctx.rawBody.size(), 256));
            AgentEvent event;
            event.type = AgentEvent::Type::Error;
            event.errorMessage = "Request failed with HTTP " + std::to_string(responseCode) + (snippet.empty() ? "." : (": " + snippet));
            emitEvent(ctx, std::move(event));
        }
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
}

std::string OpenAiCompatibleBackend::checkConnection(const AgentBackendConfig& config)
{
    CURL* curl = curl_easy_init();
    if (curl == nullptr) {
        return "Failed to initialize libcurl.";
    }

    std::string url = config.baseUrl;
    while (!url.empty() && url.back() == '/') {
        url.pop_back();
    }
    url += "/models";

    const std::string auth = buildAuthorizationHeader(config);

    struct curl_slist* headers = nullptr;
    if (!auth.empty()) {
        headers = curl_slist_append(headers, auth.c_str());
    }

    StreamContext ctx;

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &ctx);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);
#ifdef _WIN32
    curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, loadWindowsCaStore);
#endif

    const CURLcode performResult = curl_easy_perform(curl);

    long responseCode = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &responseCode);

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (performResult != CURLE_OK) {
        return std::string("Network error: ") + curl_easy_strerror(performResult);
    }

    if (responseCode >= 400) {
        return "HTTP error " + std::to_string(responseCode);
    }

    return std::string();
}
