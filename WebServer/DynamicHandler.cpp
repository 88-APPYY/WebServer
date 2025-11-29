// @Author Your Name
// @Email your.email@example.com
#include "DynamicHandler.h"
#include <sstream>
#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <fstream>
#include <json/json.h> // 需要安装jsoncpp库

// 静态成员初始化
DynamicHandler* DynamicHandler::instance_ = nullptr;
std::mutex DynamicHandler::instance_mutex_;

DynamicHandler::DynamicHandler() 
    : max_connections_(10), min_connections_(2), connection_timeout_(30), 
      db_port_(3306), max_qps_per_ip_(100), max_qps_per_api_(1000) {
}

DynamicHandler::~DynamicHandler() {
    // 清理数据库连接池
    std::lock_guard<std::mutex> lock(db_mutex_);
    while (!free_connections_.empty()) {
        free_connections_.pop();
    }
    while (!used_connections_.empty()) {
        used_connections_.pop();
    }
}

DynamicHandler& DynamicHandler::getInstance() {
    std::lock_guard<std::mutex> lock(instance_mutex_);
    if (instance_ == nullptr) {
        instance_ = new DynamicHandler();
    }
    return *instance_;
}

bool DynamicHandler::parseDynamicRequest(const std::string& request_line, std::string& path, 
                                       std::unordered_map<std::string, std::string>& params, 
                                       std::string& method) {
    // 解析方法
    size_t method_end = request_line.find(' ');
    if (method_end == std::string::npos) {
        return false;
    }
    method = request_line.substr(0, method_end);
    std::transform(method.begin(), method.end(), method.begin(), ::toupper);
    
    // 解析URI
    size_t uri_start = method_end + 1;
    size_t uri_end = request_line.find(' ', uri_start);
    if (uri_end == std::string::npos) {
        return false;
    }
    std::string uri = request_line.substr(uri_start, uri_end - uri_start);
    
    // 分离路径和参数
    size_t param_start = uri.find('?');
    if (param_start == std::string::npos) {
        path = uri;
    } else {
        path = uri.substr(0, param_start);
        std::string param_str = uri.substr(param_start + 1);
        
        // 解析参数
        size_t pos = 0;
        while (pos < param_str.size()) {
            size_t eq_pos = param_str.find('=', pos);
            size_t amp_pos = param_str.find('&', pos);
            
            if (eq_pos == std::string::npos) {
                break;
            }
            
            std::string key = param_str.substr(pos, eq_pos - pos);
            std::string value;
            if (amp_pos == std::string::npos) {
                value = param_str.substr(eq_pos + 1);
                pos = param_str.size();
            } else {
                value = param_str.substr(eq_pos + 1, amp_pos - eq_pos - 1);
                pos = amp_pos + 1;
            }
            
            // URL解码
            std::string decoded_value;
            for (size_t i = 0; i < value.size(); ++i) {
                if (value[i] == '%') {
                    if (i + 2 < value.size()) {
                        char hex[3] = {value[i+1], value[i+2], '\0'};
                        int c = std::stoi(hex, nullptr, 16);
                        decoded_value += static_cast<char>(c);
                        i += 2;
                    }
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

bool DynamicHandler::isDynamicRequest(const std::string& path) {
    // 简单判断：以/api/开头的请求视为动态请求
    return path.find("/api/") == 0;
}

bool DynamicHandler::initDatabasePool(int max_connections, int min_connections, 
                                     int connection_timeout, const std::string& host, 
                                     const std::string& user, const std::string& password, 
                                     const std::string& database, int port) {
    max_connections_ = max_connections;
    min_connections_ = min_connections;
    connection_timeout_ = connection_timeout;
    db_host_ = host;
    db_user_ = user;
    db_password_ = password;
    db_database_ = database;
    db_port_ = port;
    
    // 初始化最小连接数
    std::lock_guard<std::mutex> lock(db_mutex_);
    for (int i = 0; i < min_connections_; ++i) {
        auto conn = std::make_shared<DatabaseConnection>();
        if (conn->connect(host, user, password, database, port)) {
            free_connections_.push(conn);
        } else {
            return false;
        }
    }
    
    return true;
}

bool DynamicHandler::initRateLimiter(int max_qps_per_ip, int max_qps_per_api, 
                                    const std::string& config_file) {
    max_qps_per_ip_ = max_qps_per_ip;
    max_qps_per_api_ = max_qps_per_api;
    
    // 从配置文件加载限流规则（可选）
    if (!config_file.empty()) {
        std::ifstream infile(config_file);
        if (infile.is_open()) {
            // 简单的配置文件解析：每行格式 key=value
            std::string line;
            while (std::getline(infile, line)) {
                size_t eq_pos = line.find('=');
                if (eq_pos != std::string::npos) {
                    std::string key = line.substr(0, eq_pos);
                    std::string value = line.substr(eq_pos + 1);
                    
                    if (key == "max_qps_per_ip") {
                        max_qps_per_ip_ = std::stoi(value);
                    } else if (key == "max_qps_per_api") {
                        max_qps_per_api_ = std::stoi(value);
                    }
                }
            }
            infile.close();
        }
    }
    
    return true;
}

bool DynamicHandler::checkRateLimit(const std::string& ip, const std::string& api) {
    std::lock_guard<std::mutex> lock(rate_limit_mutex_);
    
    // 检查IP维度限流
    if (!checkAndUpdateRateLimit(ip_rate_limits_, ip, max_qps_per_ip_)) {
        return false;
    }
    
    // 检查API维度限流
    if (!checkAndUpdateRateLimit(api_rate_limits_, api, max_qps_per_api_)) {
        return false;
    }
    
    return true;
}

bool DynamicHandler::checkAndUpdateRateLimit(std::unordered_map<std::string, RateLimitInfo>& limits, 
                                            const std::string& key, int max_qps) {
    auto now = std::chrono::steady_clock::now();
    
    if (limits.find(key) == limits.end()) {
        // 新的key，初始化
        limits[key] = {1, now};
        return true;
    }
    
    RateLimitInfo& info = limits[key];
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - info.window_start);
    
    if (duration.count() >= time_window_seconds_) {
        // 时间窗口已过，重置
        info.count = 1;
        info.window_start = now;
        return true;
    }
    
    if (info.count >= max_qps) {
        // 超过限流阈值
        return false;
    }
    
    // 在时间窗口内，计数加1
    info.count++;
    return true;
}

bool DynamicHandler::handleDynamicRequest(const std::string& path, 
                                        const std::unordered_map<std::string, std::string>& params, 
                                        const std::string& method, 
                                        std::string& response) {
    // 示例：处理/api/data请求
    if (path == "/api/data") {
        if (method == "GET") {
            // 从参数获取id
            std::string id = params.count("id") ? params.at("id") : "";
            if (id.empty()) {
                response = "HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain\r\n\r\nMissing id parameter";
                return true;
            }
            
            // 生成安全的SQL查询
            std::string sql = "SELECT * FROM data WHERE id = '" + escapeSqlString(id) + "'";
            
            // 执行查询
            std::vector<std::unordered_map<std::string, std::string>> results;
            if (executeSqlQuery(sql, results)) {
                // 生成JSON响应
                std::string json = generateJsonResponse(results);
                
                // 构建HTTP响应
                std::stringstream ss;
                ss << "HTTP/1.1 200 OK\r\n";
                ss << "Content-Type: application/json\r\n";
                ss << "Content-Length: " << json.size() << "\r\n";
                ss << "Connection: Keep-Alive\r\n";
                ss << "\r\n";
                ss << json;
                
                response = ss.str();
                return true;
            } else {
                response = "HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/plain\r\n\r\nDatabase error";
                return true;
            }
        } else if (method == "POST") {
            // 处理POST请求
            // 示例：插入数据
            std::string name = params.count("name") ? params.at("name") : "";
            std::string value = params.count("value") ? params.at("value") : "";
            
            if (name.empty() || value.empty()) {
                response = "HTTP/1.1 400 Bad Request\r\nContent-Type: text/plain\r\n\r\nMissing name or value parameter";
                return true;
            }
            
            // 生成安全的SQL查询
            std::string sql = "INSERT INTO data (name, value) VALUES ('" + 
                             escapeSqlString(name) + "', '" + escapeSqlString(value) + "')";
            
            // 执行查询
            std::vector<std::unordered_map<std::string, std::string>> results;
            if (executeSqlQuery(sql, results)) {
                // 生成JSON响应
                std::string json = "{\"status\": \"success\", \"message\": \"Data inserted successfully\"}";
                
                // 构建HTTP响应
                std::stringstream ss;
                ss << "HTTP/1.1 201 Created\r\n";
                ss << "Content-Type: application/json\r\n";
                ss << "Content-Length: " << json.size() << "\r\n";
                ss << "Connection: Keep-Alive\r\n";
                ss << "\r\n";
                ss << json;
                
                response = ss.str();
                return true;
            } else {
                response = "HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/plain\r\n\r\nDatabase error";
                return true;
            }
        } else {
            response = "HTTP/1.1 405 Method Not Allowed\r\nContent-Type: text/plain\r\n\r\nMethod not allowed";
            return true;
        }
    }
    
    // 未匹配到任何动态请求
    response = "HTTP/1.1 404 Not Found\r\nContent-Type: text/plain\r\n\r\nDynamic endpoint not found";
    return true;
}

bool DynamicHandler::executeSqlQuery(const std::string& sql, std::vector<std::unordered_map<std::string, std::string>>& results) {
    // 获取数据库连接
    auto conn = getConnection();
    if (!conn) {
        return false;
    }
    
    MYSQL* mysql = conn->getMysql();
    if (!mysql) {
        releaseConnection(conn);
        return false;
    }
    
    // 执行SQL查询
    if (mysql_query(mysql, sql.c_str()) != 0) {
        releaseConnection(conn);
        return false;
    }
    
    // 获取结果集
    MYSQL_RES* res = mysql_store_result(mysql);
    if (res == nullptr) {
        // 可能是INSERT/UPDATE/DELETE语句
        releaseConnection(conn);
        return true;
    }
    
    // 解析结果集
    int num_fields = mysql_num_fields(res);
    MYSQL_FIELD* fields = mysql_fetch_fields(res);
    
    while (MYSQL_ROW row = mysql_fetch_row(res)) {
        std::unordered_map<std::string, std::string> row_data;
        unsigned long* lengths = mysql_fetch_lengths(res);
        
        for (int i = 0; i < num_fields; ++i) {
            if (row[i] != nullptr) {
                row_data[fields[i].name] = std::string(row[i], lengths[i]);
            } else {
                row_data[fields[i].name] = "";
            }
        }
        
        results.push_back(row_data);
    }
    
    // 释放结果集
    mysql_free_result(res);
    
    // 释放数据库连接
    releaseConnection(conn);
    
    return true;
}

std::string DynamicHandler::generateJsonResponse(const std::vector<std::unordered_map<std::string, std::string>>& results) {
    Json::Value root;
    Json::FastWriter writer;
    
    for (const auto& row : results) {
        Json::Value item;
        for (const auto& pair : row) {
            item[pair.first] = pair.second;
        }
        root.append(item);
    }
    
    return writer.write(root);
}

std::string DynamicHandler::escapeSqlString(const std::string& str) {
    // 简单的SQL注入防护：转义特殊字符
    std::string escaped;
    for (char c : str) {
        switch (c) {
            case '\\': escaped += "\\\\"; break;
            case '\'': escaped += "\\'"; break;
            case '\"': escaped += "\\\""; break;
            case '\n': escaped += "\\n"; break;
            case '\r': escaped += "\\r"; break;
            case '\0': escaped += "\\0"; break;
            case '\b': escaped += "\\b"; break;
            case '\t': escaped += "\\t"; break;
            case '\Z': escaped += "\\Z"; break;
            case '\%': escaped += "\\%"; break;
            case '_': escaped += "\\_"; break;
            default: escaped += c; break;
        }
    }
    return escaped;
}

std::shared_ptr<DynamicHandler::DatabaseConnection> DynamicHandler::getConnection() {
    std::unique_lock<std::mutex> lock(db_mutex_);
    
    // 清理空闲连接
    cleanupIdleConnections();
    
    // 如果有空闲连接，直接返回
    if (!free_connections_.empty()) {
        auto conn = free_connections_.front();
        free_connections_.pop();
        used_connections_.push(conn);
        conn->resetLastUsedTime();
        return conn;
    }
    
    // 如果没有空闲连接，且当前连接数小于最大连接数，创建新连接
    if (used_connections_.size() + free_connections_.size() < max_connections_) {
        auto conn = std::make_shared<DatabaseConnection>();
        if (conn->connect(db_host_, db_user_, db_password_, db_database_, db_port_)) {
            used_connections_.push(conn);
            conn->resetLastUsedTime();
            return conn;
        }
    }
    
    // 等待连接可用
    if (db_cond_.wait_for(lock, std::chrono::seconds(connection_timeout_)) == std::cv_status::timeout) {
        return nullptr;
    }
    
    // 再次检查是否有空闲连接
    if (!free_connections_.empty()) {
        auto conn = free_connections_.front();
        free_connections_.pop();
        used_connections_.push(conn);
        conn->resetLastUsedTime();
        return conn;
    }
    
    return nullptr;
}

void DynamicHandler::releaseConnection(std::shared_ptr<DatabaseConnection> conn) {
    std::lock_guard<std::mutex> lock(db_mutex_);
    
    // 从used_connections中移除
    std::queue<std::shared_ptr<DatabaseConnection>> temp;
    while (!used_connections_.empty()) {
        auto c = used_connections_.front();
        used_connections_.pop();
        if (c != conn) {
            temp.push(c);
        }
    }
    used_connections_ = temp;
    
    // 添加到free_connections
    free_connections_.push(conn);
    conn->resetLastUsedTime();
    
    // 通知等待的线程
    db_cond_.notify_one();
}

void DynamicHandler::cleanupIdleConnections() {
    auto now = std::chrono::steady_clock::now();
    std::queue<std::shared_ptr<DatabaseConnection>> temp;
    
    while (!free_connections_.empty()) {
        auto conn = free_connections_.front();
        free_connections_.pop();
        
        auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - conn->getLastUsedTime());
        if (duration.count() < connection_timeout_) {
            temp.push(conn);
        }
    }
    
    free_connections_ = temp;
}

// DatabaseConnection类实现
DynamicHandler::DatabaseConnection::DatabaseConnection() : mysql_(nullptr) {
    mysql_ = mysql_init(nullptr);
    if (mysql_ == nullptr) {
        throw std::runtime_error("Failed to initialize MySQL connection");
    }
}

DynamicHandler::DatabaseConnection::~DatabaseConnection() {
    if (mysql_ != nullptr) {
        mysql_close(mysql_);
    }
}

bool DynamicHandler::DatabaseConnection::connect(const std::string& host, const std::string& user, 
                                                const std::string& password, const std::string& database, 
                                                int port) {
    if (mysql_ == nullptr) {
        return false;
    }
    
    // 设置字符集
    mysql_options(mysql_, MYSQL_SET_CHARSET_NAME, "utf8");
    
    // 连接数据库
    if (mysql_real_connect(mysql_, host.c_str(), user.c_str(), password.c_str(), 
                          database.c_str(), port, nullptr, 0) == nullptr) {
        return false;
    }
    
    resetLastUsedTime();
    return true;
}

MYSQL* DynamicHandler::DatabaseConnection::getMysql() {
    return mysql_;
}

void DynamicHandler::DatabaseConnection::resetLastUsedTime() {
    last_used_time_ = std::chrono::steady_clock::now();
}

std::chrono::steady_clock::time_point DynamicHandler::DatabaseConnection::getLastUsedTime() const {
    return last_used_time_;
}
