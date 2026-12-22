// SpecGram transport: one curl_multi thread serving every request, plus
// the per-chat ordered worker pool used by the dispatcher.
#include "specgram.hpp"

#include <curl/curl.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#ifdef _WIN32
#include <windows.h>
#endif

namespace specgram {
namespace detail {

struct CurlMultiClient::Job {
    HttpRequest                     request;
    std::promise<Result<HttpResponse>> promise;
    CURL*                           easy = nullptr;
    curl_mime*                      mime = nullptr;
    curl_slist*                     headers = nullptr;
    std::string                     response;
    bool                            body_too_large = false;
    bool                            finished = false;
    void set_result(Result<HttpResponse> result) {
        if (finished) return;
        finished = true;
        if (request.on_done) request.on_done(std::move(result));
        else promise.set_value(std::move(result));
    }
};

namespace {

// Cap a single response (file downloads included) so a broken or hostile
// server cannot exhaust memory. 256 MiB is well above Telegram's limits.
constexpr size_t kMaxResponseBytes = 256u * 1024u * 1024u;

size_t write_cb(char* ptr, size_t size, size_t nmemb, void* user) {
    auto* job = static_cast<CurlMultiClient::Job*>(user);
    const size_t bytes = size * nmemb;
    if (job->response.size() > kMaxResponseBytes - bytes) {
        job->body_too_large = true;
        return 0;   // curl aborts with CURLE_WRITE_ERROR
    }
    job->response.append(ptr, bytes);
    return bytes;
}

std::string base_name_of(const std::string& path) {
    std::size_t slash = path.find_last_of("/\\");
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

Error transport_error(const std::string& message) {
    Error e;
    e.network = true;
    e.description = message;
    return e;
}

bool file_readable(const std::string& path) {
    FILE* file = fopen(path.c_str(), "rb");
    if (!file) return false;
    fclose(file);
    return true;
}

// libcurl from MSYS2 has the compiled-in CA path "/ucrt64/etc/ssl/...",
// which Windows does not resolve when the exe is started outside MSYS.
// Prefer the CA bundle shipped beside the exe, then the usual locations.
std::string ca_bundle_path() {
    if (const char* env = std::getenv("CURL_CA_BUNDLE")) {
        if (*env) return std::string(); // curl reads the env variable itself
    }
    std::string dir;
#ifdef _WIN32
    char buffer[MAX_PATH];
    DWORD length = GetModuleFileNameA(NULL, buffer, MAX_PATH);
    if (length > 0 && length < MAX_PATH) {
        std::string exe(buffer, length);
        std::size_t slash = exe.find_last_of("/\\");
        if (slash != std::string::npos) dir = exe.substr(0, slash + 1);
    }
#endif
    const char* names[] = { "ca-bundle.crt", "cacert.pem" };
    for (const char* name : names) {
        std::string candidate = dir + name;
        if (file_readable(candidate)) return candidate;
    }
    const char* fallbacks[] = {
        "C:/msys64/ucrt64/etc/ssl/certs/ca-bundle.crt",
        "C:/msys64/mingw64/etc/ssl/certs/ca-bundle.crt"
    };
    for (const char* candidate : fallbacks) {
        if (file_readable(candidate)) return candidate;
    }
    return std::string();
}

} // namespace

CurlMultiClient::CurlMultiClient() {
    curl_global_init(CURL_GLOBAL_DEFAULT);
    multi_ = curl_multi_init();
}

CurlMultiClient::~CurlMultiClient() {
    stop();
    if (multi_) curl_multi_cleanup(static_cast<CURLM*>(multi_));
}

void CurlMultiClient::start() {
    bool expected = false;
    if (!running_.compare_exchange_strong(expected, true)) return;
    thread_ = std::thread([this] { loop(); });
}

void CurlMultiClient::stop() {
    if (!running_.exchange(false)) return;
    wake();
    if (thread_.joinable()) thread_.join();
}

void CurlMultiClient::wake() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        wake_flag_ = true;
    }
    cv_.notify_all();
}

std::future<Result<HttpResponse>> CurlMultiClient::submit(HttpRequest request) {
    auto job = std::make_shared<Job>();
    job->request = std::move(request);
    std::future<Result<HttpResponse>> future = job->promise.get_future();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        queue_.push_back(job);
    }
    cv_.notify_all();
    return future;
}

void CurlMultiClient::loop() {
    CURLM* multi = static_cast<CURLM*>(multi_);
    while (running_) {
        // Move due work into the multi handle.
        // Filesystem probing is only needed once per process.
        static const std::string ca_bundle = ca_bundle_path();
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto now = std::chrono::steady_clock::now();
            std::vector<std::shared_ptr<Job>> still_delayed;
            for (auto& job : delayed_) {
                if (job->request.not_before <= now) queue_.push_front(job);
                else still_delayed.push_back(job);
            }
            delayed_.swap(still_delayed);

            while (!queue_.empty()) {
                auto job = queue_.front();
                queue_.pop_front();
                if (job->request.not_before > now) {
                    delayed_.push_back(job);
                    continue;
                }
                CURL* easy = curl_easy_init();
                job->easy = easy;
                curl_easy_setopt(easy, CURLOPT_URL, job->request.url.c_str());
                curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, write_cb);
                curl_easy_setopt(easy, CURLOPT_WRITEDATA, job.get());
                curl_easy_setopt(easy, CURLOPT_TIMEOUT, job->request.timeout_sec);
                curl_easy_setopt(easy, CURLOPT_NOSIGNAL, 1L);
                if (!ca_bundle.empty()) curl_easy_setopt(easy, CURLOPT_CAINFO, ca_bundle.c_str());
                if (!job->request.proxy.empty())
                    curl_easy_setopt(easy, CURLOPT_PROXY, job->request.proxy.c_str());
                curl_slist* headers = nullptr;
                job->headers = nullptr;
                if (job->request.multipart) {
                    curl_mime* mime = curl_mime_init(easy);
                    for (const auto& field : job->request.fields) {
                        curl_mimepart* part = curl_mime_addpart(mime);
                        curl_mime_name(part, field.first.c_str());
                        curl_mime_data(part, field.second.c_str(), CURL_ZERO_TERMINATED);
                    }
                    for (const auto& part_data : job->request.parts) {
                        curl_mimepart* part = curl_mime_addpart(mime);
                        curl_mime_name(part, part_data.name.c_str());
                        const std::string filename = part_data.filename.empty()
                                ? base_name_of(part_data.data) : part_data.filename;
                        curl_mime_filename(part, filename.c_str());
                        if (part_data.is_file_path)
                            curl_mime_filedata(part, part_data.data.c_str());
                        else
                            curl_mime_data(part, part_data.data.data(), part_data.data.size());
                    }
                    job->mime = mime;
                    curl_easy_setopt(easy, CURLOPT_MIMEPOST, mime);
                } else if (!job->request.body.empty()) {
                    headers = curl_slist_append(headers, "Content-Type: application/json");
                    curl_easy_setopt(easy, CURLOPT_HTTPHEADER, headers);
                    curl_easy_setopt(easy, CURLOPT_POSTFIELDS, job->request.body.c_str());
                    curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE_LARGE,
                                     (curl_off_t)job->request.body.size());
                }
                job->headers = headers;
                active_[easy] = job;
                curl_multi_add_handle(multi, easy);
            }
        }

        int still_running = 0;
        curl_multi_perform(multi, &still_running);

        CURLMsg* msg = nullptr;
        int msgs_left = 0;
        while ((msg = curl_multi_info_read(multi, &msgs_left)) != nullptr) {
            if (msg->msg != CURLMSG_DONE) continue;
            CURL* easy = msg->easy_handle;
            auto it = active_.find(easy);
            if (it == active_.end()) continue;
            auto job = it->second;
            active_.erase(it);
            curl_multi_remove_handle(multi, easy);

            long status = 0;
            curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
            HttpResponse response;
            response.status = status;
            response.body = job->response;
            response.transport_ok = (msg->data.result == CURLE_OK);

            bool retry = false;
            if (running_ && job->request.attempt < job->request.max_retries && retry_decider) {
                HttpRequest retry_req = job->request;
                retry = retry_decider(response, retry_req);
                if (retry) {
                    retry_req.attempt = job->request.attempt + 1;
                    auto retry_job = std::make_shared<Job>();
                    retry_job->request = retry_req;
                    // The retry shares the original promise via a forwarder:
                    // hand the promise over by moving the job's future chain is
                    // complex, so re-submit with the same promise object.
                    retry_job->promise = std::move(job->promise);
                    {
                        std::lock_guard<std::mutex> lock(mutex_);
                        delayed_.push_back(retry_job);
                    }
                    cv_.notify_all();
                }
            }

            if (job->mime) { curl_mime_free(job->mime); job->mime = nullptr; }
            if (job->headers) { curl_slist_free_all(job->headers); job->headers = nullptr; }
            curl_easy_cleanup(easy);
            job->easy = nullptr;

            if (!retry) {
                if (msg->data.result == CURLE_OK) {
                    response.transport_ok = true;
                    job->set_result(Result<HttpResponse>::success(response));
                } else {
                    Error e = transport_error(job->body_too_large
                        ? "response exceeds 256 MiB"
                        : curl_easy_strerror(msg->data.result));
                    e.http_status = (int)status;
                    job->set_result(Result<HttpResponse>::failure(e));
                }
            }
        }

        if (active_.empty()) {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait_for(lock, std::chrono::milliseconds(100),
                         [&] { return wake_flag_ || !queue_.empty() || !delayed_.empty() || !running_; });
            wake_flag_ = false;
        } else {
#if LIBCURL_VERSION_NUM >= 0x074400
            curl_multi_poll(multi, nullptr, 0, 100, nullptr);
#else
            curl_multi_wait(multi, nullptr, 0, 100, nullptr);
#endif
        }
    }

    // Shutdown: fail everything still pending so no future blocks forever.
    {
        std::lock_guard<std::mutex> lock(mutex_);
        for (auto& job : delayed_) job->set_result(Result<HttpResponse>::failure(transport_error("client stopped")));
        delayed_.clear();
        for (auto& job : queue_) job->set_result(Result<HttpResponse>::failure(transport_error("client stopped")));
        queue_.clear();
        for (auto& entry : active_) {
            curl_multi_remove_handle(multi, entry.first);
            if (entry.second->mime) curl_mime_free(entry.second->mime);
            if (entry.second->headers) curl_slist_free_all(entry.second->headers);
            curl_easy_cleanup(entry.first);
            entry.second->set_result(Result<HttpResponse>::failure(transport_error("client stopped")));
        }
        active_.clear();
    }
}

// ---------------------------------------------------------------------------
//  ThreadPool: FIFO per chat key, parallel across keys
// ---------------------------------------------------------------------------

ThreadPool::ThreadPool(int workers) : worker_count_(workers > 0 ? workers : 1) {
    for (int i = 0; i < worker_count_; ++i)
        threads_.emplace_back([this] { worker_loop(); });
}

ThreadPool::~ThreadPool() { stop(); }

void ThreadPool::stop() {
    {
        std::unique_lock<std::mutex> lock(mutex_);
        // Run queued jobs so promises set from them are fulfilled. Bound the
        // wait in case a handler blocks forever.
        cv_.wait_for(lock, std::chrono::seconds(10), [&] { return pending_ == 0; });
        stopping_ = true;
    }
    cv_.notify_all();
    for (auto& t : threads_) if (t.joinable()) t.join();
    threads_.clear();
}

void ThreadPool::submit(std::string chat_key, std::function<void()> job) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        ++pending_;
        queues_[chat_key].push_back(std::move(job));
        if (!busy_[chat_key]) {
            busy_[chat_key] = true;
            ready_.push_back([this, chat_key] { pump_key(chat_key); });
        }
    }
    cv_.notify_all();
}

void ThreadPool::pump_key(const std::string& key) {
    for (;;) {
        std::function<void()> job;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            auto it = queues_.find(key);
            if (it == queues_.end() || it->second.empty()) {
                busy_[key] = false;
                if (it != queues_.end() && it->second.empty()) queues_.erase(it);
                return;
            }
            job = std::move(it->second.front());
            it->second.pop_front();
        }
        try { job(); } catch (...) {}
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (pending_ > 0) --pending_;
        }
        cv_.notify_all();
        if (stopping_) return;
    }
}

void ThreadPool::drain() {
    std::unique_lock<std::mutex> lock(mutex_);
    cv_.wait(lock, [&] { return pending_ == 0; });
}

void ThreadPool::worker_loop() {
    for (;;) {
        std::function<void()> job;
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_.wait(lock, [&] { return stopping_ || !ready_.empty(); });
            if (ready_.empty()) {
                if (stopping_) return;
                continue;
            }
            job = std::move(ready_.front());
            ready_.pop_front();
        }
        job();
    }
}

} // namespace detail
} // namespace specgram
