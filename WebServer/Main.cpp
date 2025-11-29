// @Author Lin Ya
// @Email xxbbb@vip.qq.com
#include <getopt.h>
#include <string>
#include <iostream>
#include <signal.h>
#include <memory>
#include "EventLoop.h"
#include "Server.h"
#include "base/Logging.h"
#include "Config.h"
#include "config.h"
#include "DBPool.h"
#include "RateLimiter.h"
#include "DynamicHandler.h"


int main(int argc, char *argv[]) {
  int threadNum = 4;
  int port = 80;
  std::string logPath = "./WebServer.log";

  // 初始化动态请求处理配置
  Config::getInstance().db_config.host = "localhost";
  Config::getInstance().db_config.port = 3306;
  Config::getInstance().db_config.user = "root";
  Config::getInstance().db_config.password = "password";
  Config::getInstance().db_config.database = "test";
  Config::getInstance().db_config.pool_size = 10;
  Config::getInstance().db_config.max_idle_time = 60; // 秒
  
  // 初始化限流配置
  Config::getInstance().rate_limit_config.ip_qps_limit = 100;  // 每个IP每秒最多100请求
  Config::getInstance().rate_limit_config.api_qps_limit = 500; // 每个API每秒最多500请求
  Config::getInstance().rate_limit_config.window_size = 1;    // 1秒滑动窗口
  
  // 启用动态请求处理
  Config::getInstance().dynamic_config.enable_dynamic_requests = true;
  Config::getInstance().dynamic_config.api_prefix = "/api";
  
  // 初始化数据库连接池
  DBPoolManager::getInstance().init();
  
  // 初始化限流管理器
  RateLimiterManager::getInstance().init();
  
  // 初始化动态请求处理器
  DynamicHandlerManager::getInstance().init();

  // parse args
  int opt;
  const char *str = "t:l:p:";
  while ((opt = getopt(argc, argv, str)) != -1) {
    switch (opt) {
      case 't': {
        threadNum = atoi(optarg);
        break;
      }
      case 'l': {
        logPath = optarg;
        if (logPath.size() < 2 || optarg[0] != '/') {
          printf("logPath should start with \"/\"\n");
          abort();
        }
        break;
      }
      case 'p': {
        port = atoi(optarg);
        break;
      }
      default:
        break;
    }
  }
  Logger::setLogFileName(logPath);
// STL库在多线程上应用
#ifndef _PTHREADS
  LOG << "_PTHREADS is not defined !";
#endif
  EventLoop mainLoop;
  Server myHTTPServer(&mainLoop, threadNum, port);
  myHTTPServer.start();
  mainLoop.loop();
  return 0;
}
