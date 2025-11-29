// @Author AI Assistant
// 动态请求处理模块实现
#include "DynamicHandler.h"
#include <iostream>
#include <sstream>
#include <mysql/mysql.h>
#include <regex>
#include <cctype>

DynamicHandler::DynamicHandler() : dynamic_config_(Config::getInstance().dynamic_config) {
    db_pool_ = DBPoolManager::getInstance().getDBPool();
    rate_limiter_ = RateLimiterManager::getInstance().getRateLimiter();
    registerAPIs();
}

DynamicHandler::~DynamicHandler() {
}

bool DynamicHandler::init() {
    LOG << "动态请求处理器初始化完成，API前缀: " << dynamic_config_.api_prefix;
    return true;
}

bool DynamicHandler::handleRequest(const std::string& path, const RequestParams& params, 
                                  const std::string& method, const std::string& client_ip,
                                  std::string& response) {
    // 检查是否启用动态请求处理
    if (!dynamic_config_.enable_dynamic_requests) {
        response = generateErrorResponse(501, "Dynamic requests are disabled");
        return false;
    }
    
    // 检查是否是动态请求路径
    if (!isDynamicPath(path)) {
        return false;
    }
    
    // 提取API名称
    std::string api_name = extractAPIName(path);
    if (api_name.empty()) {
        response = generateErrorResponse(400, "Invalid API path");
        return false;
    }
    
    // 检查限流
    if (!rate_limiter_->allowRequest(client_ip, api_name)) {
        response = generateErrorResponse(429, "Too many requests");
        return true; // 返回true表示已经处理了请求（返回429）
    }
    
    LOG << "处理动态请求: " << path << ", 方法: " << method << ", 客户端IP: " << client_ip;
    
    // 执行具体的API处理逻辑
    return executeAPI(api_name, params, response);
}

bool DynamicHandler::parseURLParams(const std::string& query_string, RequestParams& params) {
    if (query_string.empty()) {
        return true;
    }
    
    std::istringstream iss(query_string);
    std::string param;
    
    while (std::getline(iss, param, '&')) {
        size_t pos = param.find('=');
        if (pos != std::string::npos) {
            std::string key = param.substr(0, pos);
            std::string value = param.substr(pos + 1);
            
            // URL解码
            std::string decoded_value;
            for (size_t i = 0; i < value.size(); ++i) {
                if (value[i] == '%' && i + 2 < value.size()) {
                    // 处理URL编码字符
                    char hex[3] = {value[i+1], value[i+2], '\0'};
                    int dec = std::stoi(hex, nullptr, 16);
                    decoded_value += static_cast<char>(dec);
                    i += 2;
                } else if (value[i] == '+') {
                    decoded_value += ' ';
                } else {
                    decoded_value += value[i];
                }
            }
            
            params[key] = decoded_value;
        }
    }
    
    return true;
}

bool DynamicHandler::parsePostParams(const std::string& body, RequestParams& params) {
    // 对于application/x-www-form-urlencoded格式，直接调用URL参数解析
    return parseURLParams(body, params);
}

std::string DynamicHandler::generateSafeSQL(const std::string& sql_template, const RequestParams& params) {
    std::string sql = sql_template;
    
    // 简单的参数替换，使用正则表达式查找${param_name}格式的占位符
    std::regex pattern("\\$\\{([^}]+)\\}");
    std::smatch match;
    
    while (std::regex_search(sql, match, pattern)) {
        std::string param_name = match[1].str();
        std::string replacement = "";
        
        // 查找参数值
        auto it = params.find(param_name);
        if (it != params.end()) {
            replacement = escapeSQLParam(it->second);
        } else {
            // 参数不存在，使用空字符串
            replacement = "''";
        }
        
        // 替换占位符
        sql = match.prefix().str() + replacement + match.suffix().str();
    }
    
    return sql;
}

std::string DynamicHandler::resultSetToJSON(MYSQL_RES* result) {
    if (!result) {
        return "[]";
    }
    
    std::stringstream json;
    json << "[";
    
    int num_fields = mysql_num_fields(result);
    MYSQL_FIELD* fields = mysql_fetch_fields(result);
    
    bool first_row = true;
    MYSQL_ROW row;
    
    while ((row = mysql_fetch_row(result))) {
        if (!first_row) {
            json << ",";
        }
        first_row = false;
        
        json << "{";
        bool first_field = true;
        
        for (int i = 0; i < num_fields; ++i) {
            if (!first_field) {
                json << ",";
            }
            first_field = false;
            
            json << '"' << fields[i].name << '":';
            
            if (row[i]) {
                // 处理字符串值，进行JSON转义
                std::string value = row[i];
                std::string escaped_value;
                for (char c : value) {
                    switch (c) {
                        case '\\': escaped_value += "\\\\";
                        break;
                        case '"': escaped_value += "\\\"";
                        break;
                        case '\n': escaped_value += "\\n";
                        break;
                        case '\r': escaped_value += "\\r";
                        break;
                        case '\t': escaped_value += "\\t";
                        break;
                        default:
                            escaped_value += c;
                    }
                }
                json << '"' << escaped_value << '"';
            } else {
                json << "null";
            }
        }
        
        json << "}";
    }
    
    json << "]";
    return json.str();
}

std::string DynamicHandler::generateErrorResponse(int code, const std::string& message) {
    std::stringstream response;
    response << "HTTP/1.1 " << code << " " << (code == 429 ? "Too Many Requests" : "Error") << "\r\n";
    response << "Content-Type: application/json\r\n";
    response << "Connection: Keep-Alive\r\n";
    
    std::stringstream json_body;
    json_body << "{\"code\":" << code << ",\"message\":\"" << message << "\"}";
    
    response << "Content-Length: " << json_body.str().size() << "\r\n\r\n";
    response << json_body.str();
    
    return response.str();
}

std::string DynamicHandler::generateSuccessResponse(const std::string& data) {
    std::stringstream response;
    response << "HTTP/1.1 200 OK\r\n";
    response << "Content-Type: application/json\r\n";
    response << "Connection: Keep-Alive\r\n";
    response << "Content-Length: " << data.size() << "\r\n\r\n";
    response << data;
    
    return response.str();
}

std::string DynamicHandler::escapeSQLParam(const std::string& param) {
    // 创建一个足够大的缓冲区
    char* escaped = new char[param.size() * 2 + 3]; // 最大可能需要2倍长度+引号
    
    // 使用MySQL的转义函数
    mysql_escape_string(escaped + 1, param.c_str(), param.size());
    escaped[0] = '\''; // 添加开始引号
    escaped[param.size() * 2 + 1] = '\''; // 添加结束引号
    escaped[param.size() * 2 + 2] = '\0'; // 添加结束符
    
    std::string result(escaped);
    delete[] escaped;
    
    return result;
}

bool DynamicHandler::isDynamicPath(const std::string& path) {
    return path.find(dynamic_config_.api_prefix) == 0;
}

std::string DynamicHandler::extractAPIName(const std::string& path) {
    // 去掉/api/前缀
    size_t prefix_len = dynamic_config_.api_prefix.size();
    if (path.size() <= prefix_len) {
        return "";
    }
    
    std::string api_part = path.substr(prefix_len);
    
    // 去掉可能的查询参数
    size_t query_pos = api_part.find('?');
    if (query_pos != std::string::npos) {
        api_part = api_part.substr(0, query_pos);
    }
    
    // 去掉可能的路径参数，只保留API名称部分
    // 例如：/api/user/123 -> user
    size_t slash_pos = api_part.find('/');
    if (slash_pos != std::string::npos) {
        api_part = api_part.substr(0, slash_pos);
    }
    
    return api_part;
}

bool DynamicHandler::executeAPI(const std::string& api_name, const RequestParams& params, 
                               std::string& response) {
    // 查找对应的API处理函数
    auto it = api_handlers_.find(api_name);
    if (it != api_handlers_.end()) {
        return it->second(params, response);
    }
    
    // API不存在
    response = generateErrorResponse(404, "API not found: " + api_name);
    return true;
}

void DynamicHandler::registerAPIs() {
    // 注册示例API
    
    // 测试API
    api_handlers_["test"] = [this](const RequestParams& params, std::string& response) {
        std::stringstream json;
        json << "{\"code\":0,\"message\":\"success\",\"data\":{\"params\":{";
        
        bool first = true;
        for (const auto& param : params) {
            if (!first) json << ",";
            first = false;
            json << '"' << param.first << '":"' << param.second << '"';
        }
        
        json << "}}}";
        response = generateSuccessResponse(json.str());
        return true;
    };
    
    // 数据库查询示例API
    api_handlers_["data"] = [this](const RequestParams& params, std::string& response) {
        try {
            // 获取数据库连接
            auto conn = db_pool_->getConnection();
            if (!conn) {
                response = generateErrorResponse(500, "Database connection failed");
                return true;
            }
            
            // 生成安全的SQL查询
            std::string table = params.count("table") ? params.at("table") : "users";
            
            // 简单的表名白名单检查
            if (table != "users" && table != "products" && table != "orders") {
                response = generateErrorResponse(400, "Invalid table name");
                return true;
            }
            
            std::string sql = "SELECT * FROM " + table;
            
            // 添加WHERE条件（如果有）
            if (params.count("id")) {
                sql += " WHERE id = " + escapeSQLParam(params.at("id"));
            }
            
            // 执行查询
            MYSQL_RES* result = conn->query(sql);
            if (!result) {
                response = generateErrorResponse(500, "Database query failed: " + conn->getError());
                return true;
            }
            
            // 转换为JSON
            std::string json_result = resultSetToJSON(result);
            mysql_free_result(result);
            
            // 生成响应
            std::stringstream json;
            json << "{\"code\":0,\"message\":\"success\",\"data\":{\"count\":1,\"items\":" << json_result << "}}";
            response = generateSuccessResponse(json.str());
            
            return true;
        } catch (const std::exception& e) {
            response = generateErrorResponse(500, "Internal error: " + std::string(e.what()));
            return true;
        }
    };
    
    // 用户信息API
    api_handlers_["user"] = [this](const RequestParams& params, std::string& response) {
        try {
            auto conn = db_pool_->getConnection();
            if (!conn) {
                response = generateErrorResponse(500, "Database connection failed");
                return true;
            }
            
            std::string sql = "SELECT * FROM users";
            
            if (params.count("username")) {
                sql += " WHERE username = " + escapeSQLParam(params.at("username"));
            } else if (params.count("id")) {
                sql += " WHERE id = " + escapeSQLParam(params.at("id"));
            }
            
            MYSQL_RES* result = conn->query(sql);
            if (!result) {
                response = generateErrorResponse(500, "Database query failed");
                return true;
            }
            
            std::string json_result = resultSetToJSON(result);
            mysql_free_result(result);
            
            std::stringstream json;
            json << "{\"code\":0,\"message\":\"success\",\"data\":{\"user\":" << json_result << "}}";
            response = generateSuccessResponse(json.str());
            
            return true;
        } catch (const std::exception& e) {
            response = generateErrorResponse(500, "Internal error");
            return true;
        }
    };
    
    LOG << "已注册 " << api_handlers_.size() << " 个API处理函数";
}
