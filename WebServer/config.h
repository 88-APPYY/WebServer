// @Author Lin Ya & AI Assistant
// @Email xxbbb@vip.qq.com
#pragma once
#include <string>

// 数据库配置
struct DBConfig {
    std::string host = "localhost";
    int port = 3306;
    std::string user = "root";
    std::string password = "";
    std::string database = "webserver";
    int max_connections = 20;      // 最大连接数
    int min_connections = 5;       // 最小空闲连接数
    int max_idle_time = 60;        // 连接最大空闲时间(秒)
    int connection_timeout = 5;    // 连接超时时间(秒)
};

// 限流配置
struct RateLimitConfig {
    int max_qps_per_ip = 100;      // 每IP最大QPS
    int max_qps_per_api = 500;     // 每API最大QPS
    int time_window = 1;           // 时间窗口大小(秒)
    int burst_size = 10;           // 突发请求允许的数量
};

// 动态请求配置
struct DynamicConfig {
    bool enable_dynamic_requests = true;  // 是否启用动态请求处理
    std::string api_prefix = "/api/";    // API路径前缀
    int max_request_size = 1024 * 1024;   // 最大请求体大小(1MB)
};

// 全局配置类
class Config {
public:
    static Config& getInstance() {
        static Config instance;
        return instance;
    }
    
    DBConfig db_config;
    RateLimitConfig rate_limit_config;
    DynamicConfig dynamic_config;
    
    // 从文件加载配置
    bool loadConfig(const std::string& config_file);
    
private:
    Config() {}  // 私有构造函数
    Config(const Config&) = delete;
    Config& operator=(const Config&) = delete;
};
