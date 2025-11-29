// @Author Trae AI
// @Email traeai@example.com
#pragma once
#include <string>
#include <unordered_map>
#include <memory>
#include "HttpData.h"
#include "DBConnectionPool.h"

class DynamicHandler {
public:
    DynamicHandler();
    ~DynamicHandler();

    // 初始化数据库连接池
    bool initDBPool(const std::string &host, const std::string &user, 
                    const std::string &password, const std::string &database, 
                    int port = 3306, int minConn = 5, int maxConn = 100, 
                    int timeout = 10000, int idleTimeout = 60000);

    // 处理动态请求
    bool handleDynamicRequest(std::shared_ptr<HttpData> httpData);

private:
    // 数据库连接池
    DBConnectionPool &dbPool_; // 数据库连接池引用

    // 解析动态路径和参数
    bool parseDynamicPath(const std::string &path, std::string &apiName, 
                           std::unordered_map<std::string, std::string> &params);

    // 解析POST请求体中的参数
    bool parsePostParams(const std::string &body, 
                          std::unordered_map<std::string, std::string> &params);

    // 生成JSON响应
    std::string generateJsonResponse(const std::unordered_map<std::string, std::string> &data);

    // 处理API请求
    bool handleApiRequest(const std::string &apiName, 
                           const std::unordered_map<std::string, std::string> &params, 
                           std::string &response);

    // 处理数据API
    bool handleDataApi(const std::unordered_map<std::string, std::string> &params, 
                        std::string &response);

    // 处理用户API
    bool handleUserApi(const std::unordered_map<std::string, std::string> &params, 
                        std::string &response);

    // 生成JSON响应
    std::string generateJsonResponse(bool success, const std::string &message, 
                                       const std::unordered_map<std::string, std::string> &data);

    // 生成JSON响应（数组版本）
    std::string generateJsonResponse(bool success, const std::string &message, 
                                       const std::vector<std::unordered_map<std::string, std::string>> &dataList);

    // 转义JSON字符串
    std::string escapeJson(const std::string &str);

    // 检查限流
    bool checkRateLimit(const std::string &ip, const std::string &apiName);

    // SQL注入防护
    std::string escapeSql(const std::string &str);
};

// 全局动态处理器实例
extern std::shared_ptr<DynamicHandler> g_dynamicHandler;
