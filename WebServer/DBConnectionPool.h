// @Author Trae AI
// @Email traeai@example.com
#pragma once
#include <string>
#include <queue>
#include <vector>
#include <memory>
#include <mutex>
#include <condition_variable>
#include <mysql/mysql.h>

class DBConnection {
public:
    DBConnection();
    ~DBConnection();

    // 连接数据库
    bool connect(const std::string &host, const std::string &user, 
                 const std::string &password, const std::string &database, 
                 int port = 3306);

    // 执行SQL查询
    MYSQL_RES *executeQuery(const std::string &sql);

    // 执行SQL更新（INSERT、UPDATE、DELETE）
    int executeUpdate(const std::string &sql);

    // 开始事务
    bool beginTransaction();

    // 提交事务
    bool commit();

    // 回滚事务
    bool rollback();

    // 获取MySQL连接对象
    MYSQL *getMysql() { return mysql_; }

    // 重置连接
    void reset();

private:
    MYSQL *mysql_; // MySQL连接对象
};

class DBConnectionPool {
public:
    ~DBConnectionPool();

    // 获取连接池实例（单例模式）
    static DBConnectionPool &getInstance();

    // 初始化连接池
    bool init(const std::string &host, const std::string &user, 
              const std::string &password, const std::string &database, 
              int port = 3306, int minConn = 5, int maxConn = 100, 
              int timeout = 10000, int idleTimeout = 60000);

    // 获取数据库连接
    std::shared_ptr<DBConnection> getConnection();

    // 释放连接池
    void destroy();

    // 获取连接池状态
    void getStatus(int &activeConn, int &idleConn);

private:
    DBConnectionPool();
    DBConnectionPool(const DBConnectionPool &) = delete;
    DBConnectionPool &operator=(const DBConnectionPool &) = delete;

    // 生产连接
    std::shared_ptr<DBConnection> produceConnection();

    // 回收连接
    void recycleConnection(std::shared_ptr<DBConnection> conn);

    // 定时清理空闲连接
    void定时清理();

private:
    std::string host_;        // 数据库主机地址
    std::string user_;        // 数据库用户名
    std::string password_;    // 数据库密码
    std::string database_;    // 数据库名称
    int port_;                 // 数据库端口

    int minConn_;              // 最小连接数
    int maxConn_;              // 最大连接数
    int timeout_;               // 获取连接超时时间（毫秒）
    int idleTimeout_;           // 空闲连接超时时间（毫秒）

    std::queue<std::shared_ptr<DBConnection>> idleConnQueue_; // 空闲连接队列
    std::vector<std::shared_ptr<DBConnection>> activeConnList_; // 活跃连接列表

    std::mutex mutex_;         // 互斥锁
    std::condition_variable cond_; // 条件变量

    bool isInitialized_;        // 连接池是否已初始化
    bool isDestroyed_;          // 连接池是否已销毁
};

// 全局数据库连接池实例
extern DBConnectionPool &g_dbConnectionPool;
