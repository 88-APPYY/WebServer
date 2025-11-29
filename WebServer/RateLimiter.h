// @Author AI Assistant
// 限流模块
#pragma once
#include <string>
#include <unordered_map>
#include <mutex>
#include <atomic>
#include <chrono>
#include <memory>
#include "config.h"
#include "base/Logging.h"

// 时间窗口计数器
struct WindowCounter {
    std::atomic<int> count;                // 请求计数
    std::chrono::steady_clock::time_point reset_time;  // 重置时间
    
    WindowCounter() : count(0) {
        reset_time = std::chrono::steady_clock::now();
    }
};

// 限流器类
class RateLimiter {
public:
    RateLimiter();
    ~RateLimiter();
    
    // 初始化限流器
    void init(const RateLimitConfig& config);
    
    // 检查是否允许请求（基于IP）
    bool allowRequestByIP(const std::string& ip);
    
    // 检查是否允许请求（基于API）
    bool allowRequestByAPI(const std::string& api_path);
    
    // 检查是否允许请求（同时基于IP和API）
    bool allowRequest(const std::string& ip, const std::string& api_path);
    
    // 重置时间窗口
    void resetWindows();
    
    // 更新配置
    void updateConfig(const RateLimitConfig& config);
    
    // 获取统计信息
    void getStatistics(std::string& stats);
    
private:
    // 检查并重置时间窗口
    void checkAndResetWindow(WindowCounter& counter, const std::string& key, bool is_ip);
    
    // 限流配置
    RateLimitConfig config_;
    
    // IP维度的计数器
    std::unordered_map<std::string, WindowCounter> ip_counters_;
    mutable std::mutex ip_mutex_;
    
    // API维度的计数器
    std::unordered_map<std::string, WindowCounter> api_counters_;
    mutable std::mutex api_mutex_;
    
    // 上次重置所有窗口的时间
    std::chrono::steady_clock::time_point last_global_reset_;
};

// 全局限流器单例
class RateLimiterManager {
public:
    static RateLimiterManager& getInstance() {
        static RateLimiterManager instance;
        return instance;
    }
    
    RateLimiter* getRateLimiter() { return rate_limiter_.get(); }
    
    void init(const RateLimitConfig& config) {
        if (!rate_limiter_) {
            rate_limiter_.reset(new RateLimiter());
        }
        rate_limiter_->init(config);
    }
    
private:
    RateLimiterManager() : rate_limiter_(nullptr) {}
    ~RateLimiterManager() {}
    
    std::unique_ptr<RateLimiter> rate_limiter_;
};
