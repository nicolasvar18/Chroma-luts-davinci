#ifndef _CHROMA_HTTP_CLIENT_H_
#define _CHROMA_HTTP_CLIENT_H_

#include <string>
#include <vector>
#include <utility>

namespace Chroma {

struct HttpResponse {
    bool ok = false;        // transport succeeded (any HTTP status)
    int status = 0;         // HTTP status code
    std::string body;
    std::string error;      // transport error description
};

// Blocking HTTPS POST with a JSON body. Implemented with NSURLSession (macOS), WinHTTP (Windows)
// and the curl command line tool (Linux). timeoutSeconds covers the whole request.
HttpResponse HttpPostJson(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                          const std::string& body, int timeoutSeconds);

} // namespace Chroma

#endif
