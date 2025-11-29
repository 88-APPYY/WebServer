// @Author Your Name
// @Email your.email@example.com
#ifndef DYNAMICHANDLER_H
#define DYNAMICHANDLER_H

#include <string>
#include <unordered_map>
#include <vector>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <queue>
#include <chrono>
#include <mysql/mysql.h>

class DynamicHandler {
public:
    // 单例模式
    static DynamicHandler& getInstance();
    
    // 解析动态请求路径和参数
    bool parseDynamicRequest(const std::string& request_line, std::string& path, 
                           std::unordered_map<std::string, std::string>& params, 
                           std::string& method);
    
    // 处理动态请求
    bool handleDynamicRequest(const std::string& path, 
                            const std::unordered_map<std::string, std::string>& params, 
                            const std::string& method, 
                            std::string& response);
    
    // 检查是否为动态请求
    bool isDynamicRequest(const std::string& path);
    
    // 初始化数据库连接池
    bool initDatabasePool(int max_connections, int min_connections, 
                         int connection_timeout, const std::string& host, 
                         const std::string& user, const std::string& password, 
                         const std::string& database, int port);
    
    // 初始化限流机制
    bool initRateLimiter(int max_qps_per_ip, int max_qps_per_api, 
                        const std::string& config_file);
    
    // 检查请求是否超过限流阈值
    bool checkRateLimit(const std::string& ip, const std::string& api);
    
private:
    DynamicHandler();
    ~DynamicHandler();
    DynamicHandler(const DynamicHandler&) = delete;
    DynamicHandler& operator=(const DynamicHandler&) = delete;
    
    // 数据库连接池相关
    class DatabaseConnection {
    public:
        DatabaseConnection();
        ~DatabaseConnection();
        
        bool connect(const std::string& host, const std::string& user, 
                    const std::string& password, const std::string& database, 
                    int port);
        
        MYSQL* getMysql();
        
        void resetLastUsedTime();
        std::chrono::steady_clock::time_point getLastUsedTime() const;
        
private:
        MYSQL* mysql_;
        std::chrono::steady_clock::time_point last_used_time_;
    };
    
    std::queue<std::shared_ptr<DatabaseConnection>> free_connections_;
    std::queue<std::shared_ptr<DatabaseConnection>> used_connections_;
    std::mutex db_mutex_;
    std::condition_variable db_cond_;
    
    int max_connections_;
    int min_connections_;
    int connection_timeout_;
    std::string db_host_;
    std::string db_user_;
    std::string db_password_;
    std::string db_database_;
    int db_port_;
    
    std::shared_ptr<DatabaseConnection> getConnection();
    void releaseConnection(std::shared_ptr<DatabaseConnection> conn);
    void cleanupIdleConnections();
    
    // 限流相关
    struct RateLimitInfo {
        int count;
        std::chrono::steady_clock::time_point window_start;
    };
    
    std::unordered_map<std::string, RateLimitInfo> ip_rate_limits_;
    std::unordered_map<std::string, RateLimitInfo> api_rate_limits_;
    std::mutex rate_limit_mutex_;
    
    int max_qps_per_ip_;
    int max_qps_per_api_;
    const int time_window_seconds_ = 1; // 1秒时间窗口
    
    bool checkAndUpdateRateLimit(std::unordered_map<std::string, RateLimitInfo>& limits, 
                                const std::string& key, int max_qps);
    
    // SQL查询和JSON生成
    bool executeSqlQuery(const std::string& sql, std::vector<std::unordered_map<std::string, std::string>>& results);
    std::string generateJsonResponse(const std::vector<std::unordered_map<std::string, std::string>>& results);
    std::string escapeSqlString(const std::string& str);
};

#endif // DYNAMICHANDLER_H
