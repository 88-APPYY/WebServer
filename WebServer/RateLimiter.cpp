// @Author AI Assistant
// 限流模块实现
#include "RateLimiter.h"
#include <sstream>

RateLimiter::RateLimiter() {
    last_global_reset_ = std::chrono::steady_clock::now();
}

RateLimiter::~RateLimiter() {
}

void RateLimiter::init(const RateLimitConfig& config) {
    config_ = config;
    LOG << "限流器初始化完成，配置: 每IP QPS=" << config.max_qps_per_ip 
        << ", 每API QPS=" << config.max_qps_per_api 
        << ", 时间窗口=" << config.time_window << "秒";
}

bool RateLimiter::allowRequestByIP(const std::string& ip) {
    std::lock_guard<std::mutex> lock(ip_mutex_);
    
    // 检查并重置时间窗口
    checkAndResetWindow(ip_counters_[ip], ip, true);
    
    // 检查是否超过限制
    int current_count = ip_counters_[ip].count.load();
    if (current_count >= config_.max_qps_per_ip) {
        LOG << "IP限流触发: " << ip << ", 当前请求数: " << current_count 
            << ", 限制: " << config_.max_qps_per_ip;
        return false;
    }
    
    // 增加计数
    ip_counters_[ip].count++;
    return true;
}

bool RateLimiter::allowRequestByAPI(const std::string& api_path) {
    std::lock_guard<std::mutex> lock(api_mutex_);
    
    // 检查并重置时间窗口
    checkAndResetWindow(api_counters_[api_path], api_path, false);
    
    // 检查是否超过限制
    int current_count = api_counters_[api_path].count.load();
    if (current_count >= config_.max_qps_per_api) {
        LOG << "API限流触发: " << api_path << ", 当前请求数: " << current_count 
            << ", 限制: " << config_.max_qps_per_api;
        return false;
    }
    
    // 增加计数
    api_counters_[api_path].count++;
    return true;
}

bool RateLimiter::allowRequest(const std::string& ip, const std::string& api_path) {
    // 先检查IP限流
    if (!allowRequestByIP(ip)) {
        return false;
    }
    
    // 再检查API限流
    if (!allowRequestByAPI(api_path)) {
        return false;
    }
    
    return true;
}

void RateLimiter::resetWindows() {
    auto now = std::chrono::steady_clock::now();
    
    // 每10个时间窗口进行一次全局清理，避免内存泄漏
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - last_global_reset_);
    if (duration.count() > config_.time_window * 10) {
        {    
            std::lock_guard<std::mutex> lock(ip_mutex_);
            // 清理过期的IP计数器（超过30个时间窗口未活动的）
            auto it = ip_counters_.begin();
            while (it != ip_counters_.end()) {
                auto last_reset = std::chrono::duration_cast<std::chrono::seconds>(
                    now - it->second.reset_time);
                if (last_reset.count() > config_.time_window * 30) {
                    it = ip_counters_.erase(it);
                } else {
                    checkAndResetWindow(it->second, it->first, true);
                    ++it;
                }
            }
        }
        
        {    
            std::lock_guard<std::mutex> lock(api_mutex_);
            // 清理过期的API计数器
            auto it = api_counters_.begin();
            while (it != api_counters_.end()) {
                auto last_reset = std::chrono::duration_cast<std::chrono::seconds>(
                    now - it->second.reset_time);
                if (last_reset.count() > config_.time_window * 30) {
                    it = api_counters_.erase(it);
                } else {
                    checkAndResetWindow(it->second, it->first, false);
                    ++it;
                }
            }
        }
        
        last_global_reset_ = now;
    }
    
    // 常规的窗口重置在allowRequest时已经处理
}

void RateLimiter::updateConfig(const RateLimitConfig& config) {
    config_ = config;
    LOG << "限流器配置已更新，新配置: 每IP QPS=" << config.max_qps_per_ip 
        << ", 每API QPS=" << config.max_qps_per_api 
        << ", 时间窗口=" << config.time_window << "秒";
    
    // 更新配置后重置所有窗口
    resetWindows();
}

void RateLimiter::getStatistics(std::string& stats) {
    std::stringstream ss;
    
    ss << "限流器统计信息:\n";
    ss << "配置: 每IP QPS=" << config_.max_qps_per_ip 
       << ", 每API QPS=" << config_.max_qps_per_api 
       << ", 时间窗口=" << config_.time_window << "秒\n";
    
    {    
        std::lock_guard<std::mutex> lock(ip_mutex_);
        ss << "活跃IP数: " << ip_counters_.size() << "\n";
        
        // 输出前5个最活跃的IP
        ss << "最活跃的IP:\n";
        int count = 0;
        for (const auto& pair : ip_counters_) {
            ss << "  " << pair.first << ": " << pair.second.count << " 请求\n";
            if (++count >= 5) break;
        }
    }
    
    {    
        std::lock_guard<std::mutex> lock(api_mutex_);
        ss << "活跃API数: " << api_counters_.size() << "\n";
        
        // 输出前5个最活跃的API
        ss << "最活跃的API:\n";
        int count = 0;
        for (const auto& pair : api_counters_) {
            ss << "  " << pair.first << ": " << pair.second.count << " 请求\n";
            if (++count >= 5) break;
        }
    }
    
    stats = ss.str();
}

void RateLimiter::checkAndResetWindow(WindowCounter& counter, const std::string& key, bool is_ip) {
    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - counter.reset_time);
    
    // 如果超过时间窗口，重置计数和窗口
    if (duration.count() >= config_.time_window) {
        counter.count = 0;
        counter.reset_time = now;
        
        if (is_ip) {
            LOG << "IP窗口重置: " << key;
        } else {
            LOG << "API窗口重置: " << key;
        }
    }
}
