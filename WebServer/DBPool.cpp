// @Author AI Assistant
// 数据库连接池实现
#include "DBPool.h"
#include <iostream>
#include <stdexcept>
#include <cassert>

// DBConnection 实现
DBConnection::DBConnection(const std::string& host, int port, const std::string& user,
                         const std::string& password, const std::string& database, int timeout)
    : host_(host), port_(port), user_(user), password_(password), 
      database_(database), timeout_(timeout), connected_(false) {
    mysql_ = mysql_init(nullptr);
    if (!mysql_) {
        LOG << "MySQL初始化失败";
    }
    
    // 设置字符集为UTF-8
    mysql_options(mysql_, MYSQL_SET_CHARSET_NAME, "utf8mb4");
    // 设置超时时间
    mysql_options(mysql_, MYSQL_OPT_CONNECT_TIMEOUT, &timeout_);
}

DBConnection::~DBConnection() {
    disconnect();
    if (mysql_) {
        mysql_close(mysql_);
        mysql_ = nullptr;
    }
}

bool DBConnection::connect() {
    if (connected_) return true;
    
    if (!mysql_) {
        mysql_ = mysql_init(nullptr);
        if (!mysql_) return false;
    }
    
    if (mysql_real_connect(mysql_, host_.c_str(), user_.c_str(), password_.c_str(),
                          database_.c_str(), port_, nullptr, 0)) {
        connected_ = true;
        resetLastUsedTime();
        LOG << "数据库连接成功: " << host_ << ":" << port_;
        return true;
    } else {
        LOG << "数据库连接失败: " << mysql_error(mysql_);
        return false;
    }
}

void DBConnection::disconnect() {
    if (connected_ && mysql_) {
        mysql_close(mysql_);
        mysql_ = mysql_init(nullptr);
        connected_ = false;
        LOG << "数据库连接已断开";
    }
}

MYSQL_RES* DBConnection::query(const std::string& sql) {
    if (!isValid()) {
        if (!reconnect()) {
            return nullptr;
        }
    }
    
    resetLastUsedTime();
    
    if (mysql_query(mysql_, sql.c_str()) != 0) {
        LOG << "SQL查询失败: " << mysql_error(mysql_);
        LOG << "SQL: " << sql;
        return nullptr;
    }
    
    return mysql_store_result(mysql_);
}

bool DBConnection::execute(const std::string& sql) {
    if (!isValid()) {
        if (!reconnect()) {
            return false;
        }
    }
    
    resetLastUsedTime();
    
    if (mysql_query(mysql_, sql.c_str()) != 0) {
        LOG << "SQL执行失败: " << mysql_error(mysql_);
        LOG << "SQL: " << sql;
        return false;
    }
    
    return true;
}

int DBConnection::affectedRows() const {
    return mysql_affected_rows(mysql_);
}

std::string DBConnection::getError() const {
    if (mysql_) {
        return mysql_error(mysql_);
    }
    return "MySQL连接未初始化";
}

bool DBConnection::isValid() const {
    return connected_ && mysql_ != nullptr;
}

void DBConnection::resetLastUsedTime() {
    last_used_time_ = std::chrono::steady_clock::now();
}

bool DBConnection::isExpired(int maxIdleTime) const {
    auto now = std::chrono::steady_clock::now();
    auto duration = std::chrono::duration_cast<std::chrono::seconds>(now - last_used_time_);
    return duration.count() > maxIdleTime;
}

bool DBConnection::ping() {
    if (!mysql_) return false;
    
    resetLastUsedTime();
    return mysql_ping(mysql_) == 0;
}

// 重新连接
bool DBConnection::reconnect() {
    disconnect();
    return connect();
}

// DBPool 实现
DBPool::DBPool() : total_connections_(0), active_connections_(0), shutdown_(false) {
}

DBPool::~DBPool() {
    shutdown();
}

bool DBPool::init(const DBConfig& config) {
    config_ = config;
    
    // 初始化最小连接数
    for (int i = 0; i < config.min_connections; ++i) {
        auto conn = createConnection();
        if (conn) {
            idle_connections_.push(conn);
            total_connections_++;
        }
    }
    
    LOG << "数据库连接池初始化完成，创建了 " << total_connections_ << " 个连接";
    return total_connections_ >= config.min_connections;
}

std::shared_ptr<DBConnection> DBPool::getConnection(int timeout) {
    if (shutdown_) {
        LOG << "连接池已关闭";
        return nullptr;
    }
    
    std::unique_lock<std::mutex> lock(mutex_);
    
    // 根据timeout决定等待策略
    if (timeout < 0) {
        // 无限等待，直到有连接可用或连接池关闭
        cond_.wait(lock, [this] { 
            return !idle_connections_.empty() || shutdown_ || total_connections_ < config_.max_connections; 
        });
    } else {
        // 有限等待
        auto wait_result = cond_.wait_for(lock, std::chrono::milliseconds(timeout),
            [this] { 
                return !idle_connections_.empty() || shutdown_ || total_connections_ < config_.max_connections; 
            });
        if (!wait_result) {
            LOG << "获取数据库连接超时";
            return nullptr;
        }
    }
    
    if (shutdown_) {
        return nullptr;
    }
    
    std::shared_ptr<DBConnection> conn;
    
    // 如果有空闲连接，直接使用
    if (!idle_connections_.empty()) {
        conn = idle_connections_.front();
        idle_connections_.pop();
        
        // 检查连接是否有效
        if (!conn->isValid() || !conn->ping()) {
            LOG << "空闲连接失效，尝试重新连接";
            if (!conn->reconnect()) {
                total_connections_--;
                // 尝试创建新连接
                conn = createConnection();
                if (conn) {
                    total_connections_++;
                }
            }
        }
    } else if (total_connections_ < config_.max_connections) {
        // 如果没有空闲连接但未达到最大连接数，创建新连接
        conn = createConnection();
        if (conn) {
            total_connections_++;
        }
    }
    
    if (conn) {
        active_connections_++;
        LOG << "获取数据库连接成功，活跃连接数: " << active_connections_;
    }
    
    return conn;
}

void DBPool::releaseConnection(std::shared_ptr<DBConnection> conn) {
    if (!conn || shutdown_) {
        return;
    }
    
    {    
        std::lock_guard<std::mutex> lock(mutex_);
        active_connections_--;
        
        // 检查连接是否有效，如果无效则不返回池中
        if (conn->isValid()) {
            idle_connections_.push(conn);
            LOG << "数据库连接已释放回池，空闲连接数: " << idle_connections_.size();
        } else {
            total_connections_--;
            LOG << "无效连接已丢弃，总连接数: " << total_connections_;
        }
    }
    
    // 通知等待的线程有新连接可用
    cond_.notify_one();
}

void DBPool::shutdown() {
    {    
        std::lock_guard<std::mutex> lock(mutex_);
        shutdown_ = true;
        
        // 清空空闲连接队列
        while (!idle_connections_.empty()) {
            idle_connections_.pop();
            total_connections_--;
        }
    }
    
    // 通知所有等待的线程
    cond_.notify_all();
    LOG << "数据库连接池已关闭";
}

void DBPool::adjustSize(int threadCount) {
    std::lock_guard<std::mutex> lock(mutex_);
    
    // 根据线程数动态调整连接池大小
    int target_size = std::min(config_.max_connections, threadCount * 2);
    
    // 如果目标大小大于当前总连接数，创建新连接
    while (total_connections_ < target_size && idle_connections_.size() < config_.max_connections) {
        auto conn = createConnection();
        if (conn) {
            idle_connections_.push(conn);
            total_connections_++;
        } else {
            break;
        }
    }
    
    LOG << "连接池大小已调整: " << total_connections_;
}

void DBPool::cleanupExpiredConnections() {
    std::lock_guard<std::mutex> lock(mutex_);
    
    int expired_count = 0;
    std::queue<std::shared_ptr<DBConnection>> valid_connections;
    
    // 检查并清理过期连接
    while (!idle_connections_.empty()) {
        auto conn = idle_connections_.front();
        idle_connections_.pop();
        
        if (conn->isExpired(config_.max_idle_time)) {
            total_connections_--;
            expired_count++;
        } else {
            valid_connections.push(conn);
        }
    }
    
    // 将有效连接放回队列
    idle_connections_ = std::move(valid_connections);
    
    LOG << "清理了 " << expired_count << " 个过期连接，剩余空闲连接: " << idle_connections_.size();
    
    // 确保连接数不低于最小连接数
    while (total_connections_ < config_.min_connections) {
        auto conn = createConnection();
        if (conn) {
            idle_connections_.push(conn);
            total_connections_++;
        } else {
            break;
        }
    }
}

void DBPool::getStatus(int& total, int& idle, int& active) {
    std::lock_guard<std::mutex> lock(mutex_);
    total = total_connections_;
    idle = idle_connections_.size();
    active = active_connections_;
}

std::shared_ptr<DBConnection> DBPool::createConnection() {
    std::shared_ptr<DBConnection> conn(
        new DBConnection(config_.host, config_.port, config_.user, 
                        config_.password, config_.database, config_.connection_timeout),
        [this](DBConnection* c) { safeDeleteConnection(c); });
    
    if (conn->connect()) {
        return conn;
    }
    
    return nullptr;
}

void DBPool::safeDeleteConnection(DBConnection* conn) {
    if (conn) {
        delete conn;
    }
}
