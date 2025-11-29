// @Author: LinYa
// @Email: ya.lin@erlang-solutions.com
#include "HttpData.h"
#include "base/Logging.h"
#include "Util.h"
#include "DynamicHandler.h"
#include <sys/stat.h>
#include <sys/mman.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <cstring>
#include <algorithm>
#include <iterator>

using namespace std;

const int DEFAULT_KEEP_ALIVE_TIME = 5;

MimeType::MimeType() {
  mime.insert({"html", "text/html"});
  mime.insert({"htm", "text/html"});
  mime.insert({"css", "text/css"});
  mime.insert({"js", "application/javascript"});
  mime.insert({"json", "application/json"});
  mime.insert({"png", "image/png"});
  mime.insert({"jpg", "image/jpeg"});
  mime.insert({"jpeg", "image/jpeg"});
  mime.insert({"gif", "image/gif"});
  mime.insert({"ico", "image/x-icon"});
  mime.insert({"svg", "image/svg+xml"});
  mime.insert({"woff", "application/font-woff"});
  mime.insert({"woff2", "application/font-woff2"});
  mime.insert({"ttf", "application/font-sfnt"});
  mime.insert({"eot", "application/vnd.ms-fontobject"});
  mime.insert({"otf", "application/font-sfnt"});
  mime.insert({"pdf", "application/pdf"});
  mime.insert({"zip", "application/zip"});
  mime.insert({"rar", "application/x-rar-compressed"});
  mime.insert({"7z", "application/x-7z-compressed"});
  mime.insert({"tar", "application/x-tar"});
  mime.insert({"gz", "application/x-gzip"});
  mime.insert({"bz2", "application/x-bzip2"});
  mime.insert({"txt", "text/plain"});
  mime.insert({"md", "text/markdown"});
  mime.insert({"xml", "application/xml"});
  mime.insert({"csv", "text/csv"});
  mime.insert({"tsv", "text/tab-separated-values"});
  mime.insert({"rtf", "application/rtf"});
  mime.insert({"swf", "application/x-shockwave-flash"});
  mime.insert({"flv", "video/x-flv"});
  mime.insert({"mp4", "video/mp4"});
  mime.insert({"avi", "video/x-msvideo"});
  mime.insert({"mov", "video/quicktime"});
  mime.insert({"wmv", "video/x-ms-wmv"});
  mime.insert({"mp3", "audio/mpeg"});
  mime.insert({"wav", "audio/x-wav"});
  mime.insert({"ogg", "audio/ogg"});
  mime.insert({"aac", "audio/aac"});
  mime.insert({"flac", "audio/flac"});
  mime.insert({"m4a", "audio/mp4"});
  mime.insert({"wma", "audio/x-ms-wma"});
  mime.insert({"default", "application/octet-stream"});
}

MimeType::~MimeType() {
  mime.clear();
}

string MimeType::getMime(const string &suffix) {
  static MimeType mime;
  auto it = mime.mime.find(suffix);
  if (it != mime.mime.end()) {
    return it->second;
  } else {
    return mime.mime["default"];
  }
}

HttpData::HttpData(EventLoop *loop, int connfd) : 
    loop_(loop), 
    fd_(connfd), 
    channel_(new Channel(loop, connfd)), 
    timer_(nullptr), 
    method_(METHOD_GET), 
    HTTPVersion_(HTTP_11), 
    state_(H_START), 
    hState_(H_START), 
    keepAlive_(false), 
    connectionState_(H_CONNECTED), 
    clientIp_(""), 
    clientPort_(0) {
  channel_->setReadCallback(bind(&HttpData::handleRead, this));
  channel_->setWriteCallback(bind(&HttpData::handleWrite, this));
  channel_->setErrorCallback(bind(&HttpData::handleError, this, fd_, 500, "Server Error!"));
  channel_->setCloseCallback(bind(&HttpData::handleClose, this));
  channel_->enableReading();
}

HttpData::~HttpData() {
  if (channel_) {
    channel_->remove();
  }
  if (fd_ >= 0) {
    close(fd_);
    fd_ = -1;
  }
}

void HttpData::handleRead() {
  int nread = 0;
  int readErrno = 0;
  string buf;
  nread = readn(fd_, buf, readErrno);
  if (nread > 0) {
    inBuffer_ += buf;
    AnalysisState ret = processRead();
    if (ret == ANALYSIS_ERROR) {
      handleError(fd_, 400, "Bad Request!");
    } else if (ret == ANALYSIS_SUCCESS) {
      channel_->disableReading();
      channel_->enableWriting();
    }
  } else if (nread == 0) {
    handleClose();
  } else {
    if (readErrno != EAGAIN && readErrno != EWOULDBLOCK) {
      LOG << "read error, errno: " << readErrno;
      handleError(fd_, 500, "Server Error!");
    }
  }
}

void HttpData::handleWrite() {
  int nwrite = 0;
  int writeErrno = 0;
  nwrite = writen(fd_, outBuffer_.c_str(), outBuffer_.size(), writeErrno);
  if (nwrite > 0) {
    outBuffer_.erase(0, nwrite);
    if (outBuffer_.empty()) {
      channel_->disableWriting();
      if (keepAlive_) {
        reset();
        channel_->enableReading();
      } else {
        handleClose();
      }
    }
  } else {
    if (writeErrno != EAGAIN && writeErrno != EWOULDBLOCK) {
      LOG << "write error, errno: " << writeErrno;
      handleError(fd_, 500, "Server Error!");
    }
  }
}

AnalysisState HttpData::processRead() {
  AnalysisState ret = ANALYSIS_AGAIN;
  while (true) {
    if (state_ == H_START) {
      if (inBuffer_.size() < 4) {
        return ANALYSIS_AGAIN;
      }
      if (inBuffer_.substr(0, 4) == "GET ") {
        method_ = METHOD_GET;
        inBuffer_.erase(0, 4);
        state_ = H_METHOD_DONE;
      } else if (inBuffer_.substr(0, 5) == "POST ") {
        method_ = METHOD_POST;
        inBuffer_.erase(0, 5);
        state_ = H_METHOD_DONE;
      } else if (inBuffer_.substr(0, 5) == "HEAD ") {
        method_ = METHOD_HEAD;
        inBuffer_.erase(0, 5);
        state_ = H_METHOD_DONE;
      } else {
        return ANALYSIS_ERROR;
      }
    }

    if (state_ == H_METHOD_DONE) {
      ParseUriState uriRet = parseURI();
      if (uriRet == PARSE_URI_AGAIN) {
        return ANALYSIS_AGAIN;
      } else if (uriRet == PARSE_URI_ERROR) {
        return ANALYSIS_ERROR;
      } else {
        state_ = H_URI_DONE;
      }
    }

    if (state_ == H_URI_DONE) {
      HeaderState headerRet = parseHeaders();
      if (headerRet == PARSE_HEADER_AGAIN) {
        return ANALYSIS_AGAIN;
      } else if (headerRet == PARSE_HEADER_ERROR) {
        return ANALYSIS_ERROR;
      } else {
        state_ = H_HEADER_DONE;
      }
    }

    if (state_ == H_HEADER_DONE) {
      if (method_ == METHOD_POST) {
        if (headers_.find("Content-Length") == headers_.end()) {
          return ANALYSIS_ERROR;
        }
        int contentLength = stoi(headers_["Content-Length"]);
        if (inBuffer_.size() < contentLength) {
          return ANALYSIS_AGAIN;
        } else {
          requestBody_ = inBuffer_.substr(0, contentLength);
          inBuffer_.erase(0, contentLength);
          state_ = H_BODY_DONE;
        }
      } else {
        state_ = H_BODY_DONE;
      }
    }

    if (state_ == H_BODY_DONE) {
      ret = analysisRequest();
      state_ = H_START;
      hState_ = H_START;
      break;
    }
  }
  return ret;
}

ParseUriState HttpData::parseURI() {
  string request_line = inBuffer_;
  size_t pos = 0;

  // filename
  pos = request_line.find("/", pos);
  if (pos < 0) {
    fileName_ = "index.html";
    HTTPVersion_ = HTTP_11;
    return PARSE_URI_SUCCESS;
  } else {
    size_t _pos = request_line.find(' ', pos);
    if (_pos < 0)
      return PARSE_URI_ERROR;
    else {
      if (_pos - pos > 1) {
        fileName_ = request_line.substr(pos + 1, _pos - pos - 1);
        size_t __pos = fileName_.find('?');
        if (__pos >= 0) {
          fileName_ = fileName_.substr(0, __pos);
        }
      }

      else
        fileName_ = "index.html";
    }
    pos = _pos;
  }
  // cout << "fileName_: " << fileName_ << endl;
  // HTTP 版本号
  pos = request_line.find("/", pos);
  if (pos < 0)
    return PARSE_URI_ERROR;
  else {
    if (request_line.size() - pos <= 3)
      return PARSE_URI_ERROR;
    else {
      string ver = request_line.substr(pos + 1, 3);
      if (ver == "1.0")
        HTTPVersion_ = HTTP_10;
      else if (ver == "1.1")
        HTTPVersion_ = HTTP_11;
      else
        return PARSE_URI_ERROR;
    }
  }
  inBuffer_ = inBuffer_.substr(pos + 4);
  return PARSE_URI_SUCCESS;
}

HeaderState HttpData::parseHeaders() {
  string &str = inBuffer_;
  int key_start = -1, key_end = -1, value_start = -1, value_end = -1;
  int now_read_line_begin = 0;
  bool notFinish = true;
  size_t i = 0;
  for (; i < str.size() && notFinish; ++i) {
    switch (hState_) {
      case H_START: {
        if (str[i] == '\n' || str[i] == '\r') break;
        hState_ = H_KEY;
        key_start = i;
        now_read_line_begin = i;
        break;
      }
      case H_KEY: {
        if (str[i] == ':') {
          key_end = i;
          if (key_end - key_start <= 0) return PARSE_HEADER_ERROR;
          hState_ = H_COLON;
        } else if (str[i] == '\n' || str[i] == '\r')
          return PARSE_HEADER_ERROR;
        break;
      }
      case H_COLON: {
        if (str[i] == ' ') {
          hState_ = H_SPACES_AFTER_COLON;
        } else
          return PARSE_HEADER_ERROR;
        break;
      }
      case H_SPACES_AFTER_COLON: {
        hState_ = H_VALUE;
        value_start = i;
        break;
      }
      case H_VALUE: {
        if (str[i] == '\r') {
          hState_ = H_CR;
          value_end = i;
          if (value_end - value_start <= 0) return PARSE_HEADER_ERROR;
        } else if (i - value_start > 255)
          return PARSE_HEADER_ERROR;
        break;
      }
      case H_CR: {
        if (str[i] == '\n') {
          hState_ = H_LF;
          string key(str.begin() + key_start, str.begin() + key_end);
          string value(str.begin() + value_start, str.begin() + value_end);
          headers_[key] = value;
          now_read_line_begin = i;
        } else
          return PARSE_HEADER_ERROR;
        break;
      }
      case H_LF: {
        if (str[i] == '\r') {
          hState_ = H_END_CR;
        } else {
          key_start = i;
          hState_ = H_KEY;
        }
        break;
      }
      case H_END_CR: {
        if (str[i] == '\n') {
          hState_ = H_END_LF;
        } else
          return PARSE_HEADER_ERROR;
        break;
      }
      case H_END_LF: {
        notFinish = false;
        key_start = i;
        now_read_line_begin = i;
        break;
      }
    }
  }
  if (hState_ == H_END_LF) {
    str = str.substr(i);
    return PARSE_HEADER_SUCCESS;
  }
  str = str.substr(now_read_line_begin);
  return PARSE_HEADER_AGAIN;
}

AnalysisState HttpData::analysisRequest() {
  // 检查是否是动态请求（以/api/开头）
  std::string requestPath = "/" + fileName_;
  if (requestPath.substr(0, 5) == "/api/") {
    // 调用动态处理器处理请求
    if (g_dynamicHandler->handleDynamicRequest(shared_from_this())) {
      return ANALYSIS_SUCCESS;
    } else {
      // 动态请求处理失败
      handleError(fd_, 500, "Internal Server Error!");
      return ANALYSIS_ERROR;
    }
  }

  if (method_ == METHOD_POST) {
    // ------------------------------------------------------
    // My CV stitching handler which requires OpenCV library
    // ------------------------------------------------------
    // string header;
    // header += string("HTTP/1.1 200 OK\r\n");
    // if(headers_.find("Connection") != headers_.end() &&
    // headers_["Connection"] == "Keep-Alive")
    // {
    //     keepAlive_ = true;
    //     header += string("Connection: Keep-Alive\r\n") + "Keep-Alive: timeout=" + to_string(DEFAULT_KEEP_ALIVE_TIME) + "\r\n";
    // }
    // int length = stoi(headers_["Content-length"]);
    // vector<char> data(inBuffer_.begin(), inBuffer_.begin() + length);
    // Mat src = imdecode(data, CV_LOAD_IMAGE_ANYDEPTH|CV_LOAD_IMAGE_ANYCOLOR);
    // //imwrite("receive.bmp", src);
    // Mat res = stitch(src);
    // vector<uchar> data_encode;
    // imencode(".png", res, data_encode);
    // header += string("Content-length: ") + to_string(data_encode.size()) + "\r\n\r\n";
    // outBuffer_ += header + string(data_encode.begin(), data_encode.end());
    // inBuffer_ = inBuffer_.substr(length);
    // return ANALYSIS_SUCCESS;
  } else if (method_ == METHOD_GET || method_ == METHOD_HEAD) {
    string header;
    header += "HTTP/1.1 200 OK\r\n";
    if (headers_.find("Connection") != headers_.end() &&
        (headers_["Connection"] == "Keep-Alive" ||
         headers_["Connection"] == "keep-alive")) {
      keepAlive_ = true;
      header += string("Connection: Keep-Alive\r\n") + "Keep-Alive: timeout=" +
                to_string(DEFAULT_KEEP_ALIVE_TIME) + "\r\n";
    }
    int dot_pos = fileName_.find('.');
    string filetype;
    if (dot_pos < 0)
      filetype = MimeType::getMime("default");
    else
      filetype = MimeType::getMime(fileName_.substr(dot_pos));

    // echo test
    if (fileName_ == "hello") {
      outBuffer_ = 
          "HTTP/1.1 200 OK\r\nContent-type: text/plain\r\n\r\nHello World";
      return ANALYSIS_SUCCESS;
    }
    if (fileName_ == "favicon.ico") {
      header += "Content-Type: image/png\r\n";
      header += "Content-Length: " + to_string(sizeof favicon) + "\r\n";
      header += "Server: LinYa's Web Server\r\n";

      header += "\r\n";
      outBuffer_ += header;
      outBuffer_ += string(favicon, favicon + sizeof favicon);
      ;
      return ANALYSIS_SUCCESS;
    }

    struct stat sbuf;
    if (stat(fileName_.c_str(), &sbuf) < 0) {
      header.clear();
      handleError(fd_, 404, "Not Found!");
      return ANALYSIS_ERROR;
    }
    header += "Content-Type: " + filetype + "\r\n";
    header += "Content-Length: " + to_string(sbuf.st_size) + "\r\n";
    header += "Server: LinYa's Web Server\r\n";
    // 头部结束
    header += "\r\n";
    outBuffer_ += header;

    if (method_ == METHOD_HEAD) return ANALYSIS_SUCCESS;

    int src_fd = open(fileName_.c_str(), O_RDONLY, 0);
    if (src_fd < 0) {
      outBuffer_.clear();
      handleError(fd_, 404, "Not Found!");
      return ANALYSIS_ERROR;
    }
    void *mmapRet = mmap(NULL, sbuf.st_size, PROT_READ, MAP_PRIVATE, src_fd, 0);
    close(src_fd);
    if (mmapRet == (void *)-1) {
      munmap(mmapRet, sbuf.st_size);
      outBuffer_.clear();
      handleError(fd_, 404, "Not Found!");
      return ANALYSIS_ERROR;
    }
    char *src_addr = static_cast<char *>(mmapRet);
    outBuffer_ += string(src_addr, src_addr + sbuf.st_size);
    ;
    munmap(mmapRet, sbuf.st_size);
    return ANALYSIS_SUCCESS;
  }
  return ANALYSIS_ERROR;
}

void HttpData::handleError(int fd, int err_num, string short_msg) {
  short_msg = " " + short_msg;
  char send_buff[4096];
  string body_buff, header_buff;
  body_buff += "<html><title>哎~出错了</title>";
  body_buff += "<body bgcolor=\"ffffff\">";
  body_buff += to_string(err_num) + short_msg;
  body_buff += "<hr><em> LinYa's Web Server</em>\n</body></html>";

  header_buff += "HTTP/1.1 " + to_string(err_num) + short_msg + "\r\n";
  header_buff += "Content-Type: text/html\r\n";
  header_buff += "Connection: Close\r\n";
  header_buff += "Content-Length: " + to_string(body_buff.size()) + "\r\n";
  header_buff += "Server: LinYa's Web Server\r\n";
  ;
  header_buff += "\r\n";
  // 错误处理不考虑writen不完的情况
  sprintf(send_buff, "%s", header_buff.c_str());
  writen(fd, send_buff, strlen(send_buff));
  sprintf(send_buff, "%s", body_buff.c_str());
  writen(fd, send_buff, strlen(send_buff));
}

void HttpData::handleClose() {
  connectionState_ = H_DISCONNECTED;
  shared_ptr<HttpData> guard(shared_from_this());
  loop_->removeFromPoller(channel_);
}

void HttpData::newEvent() {
  channel_->setEvents(DEFAULT_EVENT);
  loop_->addToPoller(channel_, DEFAULT_EXPIRED_TIME);
}

void HttpData::reset() {
  method_ = METHOD_GET;
  HTTPVersion_ = HTTP_11;
  state_ = H_START;
  hState_ = H_START;
  keepAlive_ = false;
  fileName_.clear();
  headers_.clear();
  requestBody_.clear();
  inBuffer_.clear();
  outBuffer_.clear();
  clientIp_.clear();
  clientPort_ = 0;
}

void HttpData::setTimer(shared_ptr<TimerNode> timer) {
  timer_ = timer;
}

shared_ptr<TimerNode> HttpData::getTimer() {
  return timer_;
}

int HttpData::getFd() const {
  return fd_;
}

EventLoop *HttpData::getLoop() const {
  return loop_;
}

string HttpData::getFileName() const {
  return fileName_;
}

HttpMethod HttpData::getMethod() const {
  return method_;
}

string HttpData::getPath() const {
  return "/" + fileName_;
}

string HttpData::getInBuffer() const {
  return inBuffer_;
}

string HttpData::getRequestBody() const {
  return requestBody_;
}

void HttpData::setOutBuffer(const string &outBuffer) {
  outBuffer_ = outBuffer;
}

string HttpData::getOutBuffer() const {
  return outBuffer_;
}

void HttpData::setClientIp(const string &clientIp) {
  clientIp_ = clientIp;
}

string HttpData::getClientIp() const {
  return clientIp_;
}

void HttpData::setClientPort(int clientPort) {
  clientPort_ = clientPort;
}

int HttpData::getClientPort() const {
  return clientPort_;
}
