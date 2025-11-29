// @Author AI Assistant
// 数据库连接池模块
#pragma once
#include <mysql/mysql.h>
#include <string>
#include <queue>
#include <mutex>
#include <condition_variable>
#include <atomic>
#include <memory>
#include <chrono>
#include "config.h"
#include "base/Logging.h"

// 数据库连接封装
class DBConnection {
public:
    DBConnection(const std::string& host, int port, const std::string& user, 
                const std::string& password, const std::string& database, int timeout);
    ~DBConnection();
    
    // 连接数据库
    bool connect();
    
    // 断开连接
    void disconnect();
    
    // 执行SQL查询，返回结果集
    MYSQL_RES* query(const std::string& sql);
    
    // 执行更新操作（INSERT, UPDATE, DELETE）
    bool execute(const std::string& sql);
    
    // 获取影响的行数
    int affectedRows() const;
    
    // 获取MySQL错误信息
    std::string getError() const;
    
    // 获取连接状态
    bool isValid() const;
    
    // 重置最后使用时间
    void resetLastUsedTime();
    
    // 检查连接是否超时
    bool isExpired(int maxIdleTime) const;
    
    // 测试连接是否存活
    bool ping();
    
    // 获取原生MySQL连接
    MYSQL* getMySQLHandle() { return mysql_; }
    
private:
    MYSQL* mysql_;              // MySQL连接句柄
    std::string host_;          // 数据库主机
    int port_;                  // 数据库端口
    std::string user_;          // 用户名
    std::string password_;      // 密码
    std::string database_;      // 数据库名
    int timeout_;               // 连接超时时间
    std::chrono::steady_clock::time_point last_used_time_;  // 最后使用时间
    bool connected_;            // 连接状态
};

// 数据库连接池
class DBPool {
public:
    DBPool();
    ~DBPool();
    
    // 初始化连接池
    bool init(const DBConfig& config);
    
    // 获取连接
    std::shared_ptr<DBConnection> getConnection(int timeout = -1);
    
    // 释放连接回池
    void releaseConnection(std::shared_ptr<DBConnection> conn);
    
    // 关闭连接池
    void shutdown();
    
    // 调整连接池大小
    void adjustSize(int threadCount);
    
    // 清理超时连接
    void cleanupExpiredConnections();
    
    // 获取连接池状态
    void getStatus(int& total, int& idle, int& active);
    
private:
    // 创建新连接
    std::shared_ptr<DBConnection> createConnection();
    
    // 连接池配置
    DBConfig config_;
    
    // 连接队列
    std::queue<std::shared_ptr<DBConnection>> idle_connections_;
    
    // 互斥锁和条件变量
    std::mutex mutex_;
    std::condition_variable cond_;
    
    // 连接池状态
    std::atomic<int> total_connections_;  // 总连接数
    std::atomic<int> active_connections_; // 活跃连接数
    bool shutdown_;                       // 是否关闭
    
    // 线程安全的连接删除函数，用于shared_ptr的自定义删除器
    void safeDeleteConnection(DBConnection* conn);
};

// 全局DBPool单例
class DBPoolManager {
public:
    static DBPoolManager& getInstance() {
        static DBPoolManager instance;
        return instance;
    }
    
    DBPool* getDBPool() { return db_pool_.get(); }
    
    bool init(const DBConfig& config) {
        if (!db_pool_) {
            db_pool_.reset(new DBPool());
        }
        return db_pool_->init(config);
    }
    
private:
    DBPoolManager() : db_pool_(nullptr) {}
    ~DBPoolManager() {}
    
    std::unique_ptr<DBPool> db_pool_;
};
