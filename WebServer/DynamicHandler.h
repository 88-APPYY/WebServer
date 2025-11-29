// @Author AI Assistant
// 动态请求处理模块
#pragma once
#include <string>
#include <unordered_map>
#include <memory>
#include <functional>
#include "DBPool.h"
#include "RateLimiter.h"
#include "config.h"

// 请求参数类型
typedef std::unordered_map<std::string, std::string> RequestParams;

// 动态请求处理器类
class DynamicHandler {
public:
    DynamicHandler();
    ~DynamicHandler();
    
    // 初始化动态处理器
    bool init();
    
    // 处理动态请求
    bool handleRequest(const std::string& path, const RequestParams& params, 
                      const std::string& method, const std::string& client_ip,
                      std::string& response);
    
    // 解析URL参数
    bool parseURLParams(const std::string& query_string, RequestParams& params);
    
    // 解析POST请求体参数（支持application/x-www-form-urlencoded）
    bool parsePostParams(const std::string& body, RequestParams& params);
    
    // 生成安全的SQL查询
    std::string generateSafeSQL(const std::string& sql_template, const RequestParams& params);
    
    // 将MySQL结果集转换为JSON
    std::string resultSetToJSON(MYSQL_RES* result);
    
    // 生成错误响应
    std::string generateErrorResponse(int code, const std::string& message);
    
    // 生成成功响应
    std::string generateSuccessResponse(const std::string& data);
    
    // 转义SQL参数
    std::string escapeSQLParam(const std::string& param);
    
private:
    // 检查是否是动态请求路径
    bool isDynamicPath(const std::string& path);
    
    // 从路径中提取API名称
    std::string extractAPIName(const std::string& path);
    
    // 执行具体的API处理逻辑
    bool executeAPI(const std::string& api_name, const RequestParams& params, 
                   std::string& response);
    
    // API处理函数类型定义
    typedef std::function<bool(const RequestParams&, std::string&)> APIHandler;
    
    // 注册API处理函数
    void registerAPIs();
    
    // API处理函数映射表
    std::unordered_map<std::string, APIHandler> api_handlers_;
    
    // 配置引用
    DynamicConfig& dynamic_config_;
    
    // 数据库连接池
    DBPool* db_pool_;
    
    // 限流器
    RateLimiter* rate_limiter_;
};

// 全局动态处理器单例
class DynamicHandlerManager {
public:
    static DynamicHandlerManager& getInstance() {
        static DynamicHandlerManager instance;
        return instance;
    }
    
    DynamicHandler* getDynamicHandler() { return dynamic_handler_.get(); }
    
    bool init() {
        if (!dynamic_handler_) {
            dynamic_handler_.reset(new DynamicHandler());
        }
        return dynamic_handler_->init();
    }
    
private:
    DynamicHandlerManager() : dynamic_handler_(nullptr) {}
    ~DynamicHandlerManager() {}
    
    std::unique_ptr<DynamicHandler> dynamic_handler_;
};
