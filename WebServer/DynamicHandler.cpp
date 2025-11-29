// @Author Trae AI
// @Email traeai@example.com
#include "DynamicHandler.h"
#include <sstream>
#include <algorithm>
#include <cctype>
#include <iomanip>
#include <regex>
#include "Util.h"

// 全局动态处理器实例
std::shared_ptr<DynamicHandler> g_dynamicHandler;

DynamicHandler::DynamicHandler() : dbPool_(g_dbConnectionPool), 
                                       configPath_("config/rate_limit.conf"), 
                                       lastConfigUpdate_(std::chrono::steady_clock::now()) {
    // 解析配置文件
    parseConfigFile();

    // 启动定时检查配置文件更新的线程
    std::thread configThread(&DynamicHandler::checkConfigUpdate, this);
    configThread.detach();
}

DynamicHandler::~DynamicHandler() {
}

bool DynamicHandler::initDBPool(const std::string &host, const std::string &user, 
                                  const std::string &password, const std::string &database, 
                                  int port, int minConn, int maxConn, int timeout, int idleTimeout) {
    return dbPool_.init(host, user, password, database, port, minConn, maxConn, timeout, idleTimeout);
}

bool DynamicHandler::handleDynamicRequest(std::shared_ptr<HttpData> httpData) {
    std::string path = httpData->getPath();
    std::string apiName;
    std::unordered_map<std::string, std::string> params;

    // 解析动态路径
    if (!parseDynamicPath(path, apiName, params)) {
        httpData->handleError(httpData->getFd(), 400, "Bad Request: Invalid dynamic path");
        return false;
    }

    // 解析POST请求体中的参数
    if (httpData->getMethod() == METHOD_POST) {
        std::string body = httpData->getInBuffer();
        if (!parsePostParams(body, params)) {
            httpData->handleError(httpData->getFd(), 400, "Bad Request: Invalid POST parameters");
            return false;
        }
    }

    // 检查限流
    std::string ip = httpData->getClientIp();
    if (!checkRateLimit(ip, apiName)) {
        httpData->handleError(httpData->getFd(), 429, "Too Many Requests");
        return false;
    }

    // 处理API请求
    std::string response;
    if (!handleApiRequest(apiName, params, response)) {
        httpData->handleError(httpData->getFd(), 500, "Internal Server Error");
        return false;
    }

    // 生成HTTP响应
    std::string header;
    header += "HTTP/1.1 200 OK\r\n";
    header += "Content-Type: application/json\r\n";
    header += "Content-Length: " + std::to_string(response.size()) + "\r\n";

    // 处理长连接
    if (httpData->isKeepAlive()) {
        header += "Connection: Keep-Alive\r\n";
        header += "Keep-Alive: timeout=" + std::to_string(DEFAULT_KEEP_ALIVE_TIME) + "\r\n";
    } else {
        header += "Connection: Close\r\n";
    }

    header += "Server: LinYa's Web Server\r\n";
    header += "\r\n";

    // 设置响应数据
    httpData->setOutBuffer(header + response);

    return true;
}

bool DynamicHandler::parseDynamicPath(const std::string &path, std::string &apiName, 
                                         std::unordered_map<std::string, std::string> &params) {
    // 检查是否为动态路径（以/api/开头）
    if (path.substr(0, 5) != "/api/") {
        return false;
    }

    // 提取API名称和参数部分
    size_t paramsStart = path.find('?', 5);
    if (paramsStart == std::string::npos) {
        // 没有参数
        apiName = path.substr(5);
    } else {
        // 有参数
        apiName = path.substr(5, paramsStart - 5);

        // 解析参数
        std::string paramsStr = path.substr(paramsStart + 1);
        std::stringstream ss(paramsStr);
        std::string param;

        while (std::getline(ss, param, '&')) {
            size_t eqPos = param.find('=');
            if (eqPos != std::string::npos) {
                std::string key = param.substr(0, eqPos);
                std::string value = param.substr(eqPos + 1);

                // URL解码
                std::string decodedValue;
                for (size_t i = 0; i < value.size(); ++i) {
                    if (value[i] == '%') {
                        if (i + 2 < value.size()) {
                            int hexValue;
                            std::stringstream hexSs;
                            hexSs << std::hex << value.substr(i + 1, 2);
                            hexSs >> hexValue;
                            decodedValue += static_cast<char>(hexValue);
                            i += 2;
                        }
                    } else if (value[i] == '+') {
                        decodedValue += ' ';
                    } else {
                        decodedValue += value[i];
                    }
                }

                params[key] = decodedValue;
            } else {
                // 没有值的参数
                params[param] = "";
            }
        }
    }

    return true;
}

bool DynamicHandler::parsePostParams(const std::string &body, 
                                        std::unordered_map<std::string, std::string> &params) {
    // 解析POST参数（格式与GET参数相同）
    std::stringstream ss(body);
    std::string param;

    while (std::getline(ss, param, '&')) {
        size_t eqPos = param.find('=');
        if (eqPos != std::string::npos) {
            std::string key = param.substr(0, eqPos);
            std::string value = param.substr(eqPos + 1);

            // URL解码
            std::string decodedValue;
            for (size_t i = 0; i < value.size(); ++i) {
                if (value[i] == '%') {
                    if (i + 2 < value.size()) {
                        int hexValue;
                        std::stringstream hexSs;
                        hexSs << std::hex << value.substr(i + 1, 2);
                        hexSs >> hexValue;
                        decodedValue += static_cast<char>(hexValue);
                        i += 2;
                    }
                } else if (value[i] == '+') {
                    decodedValue += ' ';
                } else {
                    decodedValue += value[i];
                }
            }

            params[key] = decodedValue;
        } else {
            // 没有值的参数
            params[param] = "";
        }
    }

    return true;
}

std::string DynamicHandler::generateJsonResponse(const std::unordered_map<std::string, std::string> &data) {
    std::stringstream ss;
    ss << "{";

    bool first = true;
    for (const auto &pair : data) {
        if (!first) {
            ss << ",";
        }
        first = false;

        // 转义字符串
        std::string escapedKey = pair.first;
        std::string escapedValue = pair.second;

        auto escape = [](const std::string &str) {
            std::stringstream ss;
            for (char c : str) {
                switch (c) {
                    case '"': ss << "\\\"";
                    case '\\': ss << "\\\\";
                    case '\b': ss << "\\b";
                    case '\f': ss << "\\f";
                    case '\n': ss << "\\n";
                    case '\r': ss << "\\r";
                    case '\t': ss << "\\t";
                    default: ss << c;
                }
            }
            return ss.str();
        };

        ss << "\"" << escape(escapedKey) << "\":\"" << escape(escapedValue) << "\"";
    }

    ss << "}";
    return ss.str();
}

bool DynamicHandler::handleApiRequest(const std::string &apiName, 
                                         const std::unordered_map<std::string, std::string> &params, 
                                         std::string &response) {
    // 根据apiName调用不同的业务逻辑
    if (apiName == "data") {
        return handleDataApi(params, response);
    } else if (apiName == "user") {
        return handleUserApi(params, response);
    }

    // 未知API
    response = "{\"status\":\"error\",\"message\":\"未知API\"}";
    return false;
}

// 处理数据API
bool DynamicHandler::handleDataApi(const std::unordered_map<std::string, std::string> &params, 
                                      std::string &response) {
    // 检查是否存在必要的参数
    if (params.find("param1") == params.end() || params.find("param2") == params.end()) {
        response = "{\"status\":\"error\",\"message\":\"缺少必要的参数\"}";
        return false;
    }

    // 获取数据库连接
    std::shared_ptr<DBConnection> conn = dbPool_.getConnection();
    if (conn == nullptr) {
        response = "{\"status\":\"error\",\"message\":\"数据库连接失败\"}";
        return false;
    }

    try {
        // 构建安全的SQL查询（使用参数转义）
        std::string param1 = escapeSql(params.at("param1"));
        std::string param2 = escapeSql(params.at("param2"));
        std::string sql = "SELECT * FROM data WHERE param1 = '" + param1 + "' AND param2 = '" + param2 + "'";

        // 执行SQL查询
        MYSQL_RES *res = conn->executeQuery(sql);
        if (res == nullptr) {
            response = "{\"status\":\"error\",\"message\":\"数据库查询失败\"}";
            return false;
        }

        // 处理查询结果
        MYSQL_ROW row;
        std::vector<std::unordered_map<std::string, std::string>> dataList;

        while ((row = mysql_fetch_row(res)) != nullptr) {
            std::unordered_map<std::string, std::string> data;
            MYSQL_FIELD *fields = mysql_fetch_fields(res);
            int numFields = mysql_num_fields(res);

            for (int i = 0; i < numFields; ++i) {
                data[fields[i].name] = row[i] != nullptr ? row[i] : "";
            }

            dataList.push_back(data);
        }

        // 释放查询结果
        mysql_free_result(res);

        // 生成JSON响应
        response = generateJsonResponse(true, "获取数据成功", dataList);

    } catch (const std::exception &e) {
        response = "{\"status\":\"error\",\"message\":\"处理请求失败: " + std::string(e.what()) + "\"}";
        return false;
    }

    // 回收数据库连接
    dbPool_.recycleConnection(conn);

    return true;
}

// 处理用户API
bool DynamicHandler::handleUserApi(const std::unordered_map<std::string, std::string> &params, 
                                      std::string &response) {
    // 检查是否存在必要的参数
    if (params.find("userId") == params.end()) {
        response = "{\"status\":\"error\",\"message\":\"缺少必要的参数userId\"}";
        return false;
    }

    // 获取数据库连接
    std::shared_ptr<DBConnection> conn = dbPool_.getConnection();
    if (conn == nullptr) {
        response = "{\"status\":\"error\",\"message\":\"数据库连接失败\"}";
        return false;
    }

    try {
        // 构建安全的SQL查询（使用参数转义）
        std::string userId = escapeSql(params.at("userId"));
        std::string sql = "SELECT * FROM users WHERE id = '" + userId + "'";

        // 执行SQL查询
        MYSQL_RES *res = conn->executeQuery(sql);
        if (res == nullptr) {
            response = "{\"status\":\"error\",\"message\":\"数据库查询失败\"}";
            return false;
        }

        // 处理查询结果
        MYSQL_ROW row = mysql_fetch_row(res);
        std::unordered_map<std::string, std::string> userData;

        if (row != nullptr) {
            MYSQL_FIELD *fields = mysql_fetch_fields(res);
            int numFields = mysql_num_fields(res);

            for (int i = 0; i < numFields; ++i) {
                userData[fields[i].name] = row[i] != nullptr ? row[i] : "";
            }
        }

        // 释放查询结果
        mysql_free_result(res);

        // 生成JSON响应
        response = generateJsonResponse(true, "获取用户信息成功", userData);

    } catch (const std::exception &e) {
        response = "{\"status\":\"error\",\"message\":\"处理请求失败: " + std::string(e.what()) + "\"}";
        return false;
    }

    // 回收数据库连接
    dbPool_.recycleConnection(conn);

    return true;
}

// 生成JSON响应
std::string DynamicHandler::generateJsonResponse(bool success, const std::string &message, 
                                                     const std::unordered_map<std::string, std::string> &data) {
    std::string response = "{\"status\":\"" + std::string(success ? "success" : "error") + ",\"message\":\"" + escapeJson(message) + ",\"data\":{";

    bool first = true;
    for (const auto &pair : data) {
        if (!first) {
            response += ",";
        }
        response += "\"" + escapeJson(pair.first) + ":\"" + escapeJson(pair.second) + "\"";
        first = false;
    }

    response += "}}";
    return response;
}

// 生成JSON响应（数组版本）
std::string DynamicHandler::generateJsonResponse(bool success, const std::string &message, 
                                                     const std::vector<std::unordered_map<std::string, std::string>> &dataList) {
    std::string response = "{\"status\":\"" + std::string(success ? "success" : "error") + ",\"message\":\"" + escapeJson(message) + ",\"data\":[";

    bool first = true;
    for (const auto &data : dataList) {
        if (!first) {
            response += ",";
        }

        response += "{";
        bool firstField = true;
        for (const auto &pair : data) {
            if (!firstField) {
                response += ",";
            }
            response += "\"" + escapeJson(pair.first) + ":\"" + escapeJson(pair.second) + "\"";
            firstField = false;
        }
        response += "}";

        first = false;
    }

    response += "]}";
    return response;
}

// 转义JSON字符串
std::string DynamicHandler::escapeJson(const std::string &str) {
    std::string escaped;
    for (char c : str) {
        switch (c) {
            case '\"': escaped += "\\\""; break;
            case '\\': escaped += "\\\\"; break;
            case '\b': escaped += "\\b"; break;
            case '\f': escaped += "\\f"; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\t': escaped += "\\t"; break;
            default: escaped += c; break;
        }
    }
    return escaped;
}

bool DynamicHandler::checkRateLimit(const std::string &ip, const std::string &apiName) {
    // 限流逻辑：示例为允许每个IP每个API每分钟100次请求
    // 实际实现中需要与定时器模块联动更新时间窗口数据
    // 这里暂时返回true，表示不限流
    return true;
}

std::string DynamicHandler::escapeSql(const std::string &str) {
    // SQL注入防护：转义特殊字符
    std::string escapedStr;
    for (char c : str) {
        switch (c) {
            case '\'': escapedStr += "\\'";
            case '"': escapedStr += "\\\"";
            case '\\': escapedStr += "\\\\";
            case '/': escapedStr += "\\/";
            case '\0': escapedStr += "\\0";
            case '\n': escapedStr += "\\n";
            case '\r': escapedStr += "\\r";
            case '\b': escapedStr += "\\b";
            case '\f': escapedStr += "\\f";
            default: escapedStr += c;
        }
    }
    return escapedStr;
}
