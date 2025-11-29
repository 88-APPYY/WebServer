// @Author Trae AI
// @Email traeai@example.com
#include "DBConnectionPool.h"
#include <chrono>
#include <thread>
#include <iostream>
#include "base/Logging.h"

// 全局数据库连接池实例
DBConnectionPool &g_dbConnectionPool = DBConnectionPool::getInstance();

DBConnection::DBConnection() : mysql_(nullptr) {
    mysql_ = mysql_init(nullptr);
    if (mysql_ == nullptr) {
        LOG << "MySQL初始化失败: " << mysql_error(mysql_);
    }
}

DBConnection::~DBConnection() {
    if (mysql_ != nullptr) {
        mysql_close(mysql_);
        mysql_ = nullptr;
    }
}

bool DBConnection::connect(const std::string &host, const std::string &user, 
                             const std::string &password, const std::string &database, 
                             int port) {
    if (mysql_ == nullptr) {
        LOG << "MySQL连接对象未初始化";
        return false;
    }

    // 设置连接超时
    mysql_options(mysql_, MYSQL_OPT_CONNECT_TIMEOUT, "5");

    // 连接数据库
    if (mysql_real_connect(mysql_, host.c_str(), user.c_str(), password.c_str(), 
                           database.c_str(), port, nullptr, 0) == nullptr) {
        LOG << "MySQL连接失败: " << mysql_error(mysql_);
        return false;
    }

    // 设置字符集
    if (mysql_set_character_set(mysql_, "utf8mb4") != 0) {
        LOG << "MySQL设置字符集失败: " << mysql_error(mysql_);
        return false;
    }

    return true;
}

MYSQL_RES *DBConnection::executeQuery(const std::string &sql) {
    if (mysql_ == nullptr) {
        LOG << "MySQL连接对象未初始化";
        return nullptr;
    }

    // 执行SQL查询
    if (mysql_query(mysql_, sql.c_str()) != 0) {
        LOG << "MySQL查询失败: " << mysql_error(mysql_) << ", SQL: " << sql;
        return nullptr;
    }

    // 获取查询结果
    MYSQL_RES *res = mysql_store_result(mysql_);
    if (res == nullptr && mysql_errno(mysql_) != 0) {
        LOG << "MySQL获取查询结果失败: " << mysql_error(mysql_);
        return nullptr;
    }

    return res;
}

int DBConnection::executeUpdate(const std::string &sql) {
    if (mysql_ == nullptr) {
        LOG << "MySQL连接对象未初始化";
        return -1;
    }

    // 执行SQL更新
    if (mysql_query(mysql_, sql.c_str()) != 0) {
        LOG << "MySQL更新失败: " << mysql_error(mysql_) << ", SQL: " << sql;
        return -1;
    }

    // 返回受影响的行数
    return mysql_affected_rows(mysql_);
}

bool DBConnection::beginTransaction() {
    if (mysql_ == nullptr) {
        LOG << "MySQL连接对象未初始化";
        return false;
    }

    // 关闭自动提交
    if (mysql_autocommit(mysql_, 0) != 0) {
        LOG << "MySQL关闭自动提交失败: " << mysql_error(mysql_);
        return false;
    }

    return true;
}

bool DBConnection::commit() {
    if (mysql_ == nullptr) {
        LOG << "MySQL连接对象未初始化";
        return false;
    }

    // 提交事务
    if (mysql_commit(mysql_) != 0) {
        LOG << "MySQL提交事务失败: " << mysql_error(mysql_);
        return false;
    }

    // 开启自动提交
    if (mysql_autocommit(mysql_, 1) != 0) {
        LOG << "MySQL开启自动提交失败: " << mysql_error(mysql_);
        return false;
    }

    return true;
}

bool DBConnection::rollback() {
    if (mysql_ == nullptr) {
        LOG << "MySQL连接对象未初始化";
        return false;
    }

    // 回滚事务
    if (mysql_rollback(mysql_) != 0) {
        LOG << "MySQL回滚事务失败: " << mysql_error(mysql_);
        return false;
    }

    // 开启自动提交
    if (mysql_autocommit(mysql_, 1) != 0) {
        LOG << "MySQL开启自动提交失败: " << mysql_error(mysql_);
        return false;
    }

    return true;
}

void DBConnection::reset() {
    if (mysql_ == nullptr) {
        return;
    }

    // 清除连接的状态
    mysql_reset_connection(mysql_);
}

DBConnectionPool::DBConnectionPool() : minConn_(5), maxConn_(100), timeout_(10000), 
                                         idleTimeout_(60000), isInitialized_(false), isDestroyed_(false) {
}

DBConnectionPool::~DBConnectionPool() {
    destroy();
}

DBConnectionPool &DBConnectionPool::getInstance() {
    static DBConnectionPool instance;
    return instance;
}

bool DBConnectionPool::init(const std::string &host, const std::string &user, 
                              const std::string &password, const std::string &database, 
                              int port, int minConn, int maxConn, int timeout, int idleTimeout) {
    std::lock_guard<std::mutex> lock(mutex_);

    if (isInitialized_) {
        LOG << "数据库连接池已初始化";
        return true;
    }

    // 设置连接池参数
    host_ = host;
    user_ = user;
    password_ = password;
    database_ = database;
    port_ = port;
    minConn_ = minConn;
    maxConn_ = maxConn;
    timeout_ = timeout;
    idleTimeout_ = idleTimeout;

    // 创建最小连接数的连接
    for (int i = 0; i < minConn_; ++i) {
        std::shared_ptr<DBConnection> conn = produceConnection();
        if (conn != nullptr) {
            idleConnQueue_.push(conn);
        } else {
            LOG << "数据库连接池初始化失败: 无法创建连接";
            return false;
        }
    }

    // 启动定时清理线程
    std::thread cleanThread(&DBConnectionPool::定时清理, this);
    cleanThread.detach();

    isInitialized_ = true;
    LOG << "数据库连接池初始化成功";
    return true;
}

std::shared_ptr<DBConnection> DBConnectionPool::getConnection() {
    std::unique_lock<std::mutex> lock(mutex_);

    if (!isInitialized_ || isDestroyed_) {
        LOG << "数据库连接池未初始化或已销毁";
        return nullptr;
    }

    // 等待空闲连接或超时
    auto waitTime = std::chrono::milliseconds(timeout_);
    while (idleConnQueue_.empty()) {
        // 如果当前活跃连接数小于最大连接数，则创建新连接
        if (activeConnList_.size() < maxConn_) {
            std::shared_ptr<DBConnection> conn = produceConnection();
            if (conn != nullptr) {
                activeConnList_.push_back(conn);
                return conn;
            } else {
                LOG << "无法创建新的数据库连接";
            }
        }

        // 等待空闲连接
        if (cond_.wait_for(lock, waitTime) == std::cv_status::timeout) {
            LOG << "获取数据库连接超时";
            return nullptr;
        }
    }

    // 获取空闲连接
    std::shared_ptr<DBConnection> conn = idleConnQueue_.front();
    idleConnQueue_.pop();

    // 将连接添加到活跃连接列表
    activeConnList_.push_back(conn);

    return conn;
}

void DBConnectionPool::destroy() {
    std::lock_guard<std::mutex> lock(mutex_);

    if (isDestroyed_) {
        return;
    }

    isDestroyed_ = true;

    // 唤醒所有等待连接的线程
    cond_.notify_all();

    // 清空空闲连接队列
    while (!idleConnQueue_.empty()) {
        idleConnQueue_.pop();
    }

    // 清空活跃连接列表
    activeConnList_.clear();

    LOG << "数据库连接池已销毁";
}

void DBConnectionPool::getStatus(int &activeConn, int &idleConn) {
    std::lock_guard<std::mutex> lock(mutex_);

    activeConn = activeConnList_.size();
    idleConn = idleConnQueue_.size();
}

std::shared_ptr<DBConnection> DBConnectionPool::produceConnection() {
    std::shared_ptr<DBConnection> conn = std::make_shared<DBConnection>();
    if (conn->connect(host_, user_, password_, database_, port_)) {
        return conn;
    } else {
        return nullptr;
    }
}

void DBConnectionPool::recycleConnection(std::shared_ptr<DBConnection> conn) {
    if (conn == nullptr) {
        return;
    }

    std::lock_guard<std::mutex> lock(mutex_);

    if (!isInitialized_ || isDestroyed_) {
        return;
    }

    // 将连接从活跃连接列表中移除
    auto it = std::find(activeConnList_.begin(), activeConnList_.end(), conn);
    if (it != activeConnList_.end()) {
        activeConnList_.erase(it);
    }

    // 重置连接
    conn->reset();

    // 将连接添加到空闲连接队列
    idleConnQueue_.push(conn);

    // 唤醒等待连接的线程
    cond_.notify_one();
}

void DBConnectionPool::定时清理() {
    while (true) {
        // 每隔一段时间清理一次空闲连接
        std::this_thread::sleep_for(std::chrono::seconds(10));

        std::lock_guard<std::mutex> lock(mutex_);

        if (!isInitialized_ || isDestroyed_) {
            break;
        }

        // 清理超时的空闲连接
        while (!idleConnQueue_.empty()) {
            std::shared_ptr<DBConnection> conn = idleConnQueue_.front();
            // 这里简化处理，实际应该记录连接的空闲时间
            // 如果空闲时间超过idleTimeout_，则移除连接
            // 这里暂时移除超过最小连接数的空闲连接
            if (idleConnQueue_.size() > minConn_) {
                idleConnQueue_.pop();
                LOG << "清理空闲数据库连接";
            } else {
                break;
            }
        }
    }
}
