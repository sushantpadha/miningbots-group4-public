# EchoServer
## References
- [uWebSockets and CMake](https://stackoverflow.com/questions/75777485/integrating-uwebsockets-into-a-cmake-project)
- [Echo Server Example](https://github.com/uNetworking/uWebSockets/blob/master/examples/EchoServer.cpp)
- [Echo Server can't compile](https://stackoverflow.com/questions/67298358/error-no-matching-function-for-call-to-uwstemplatedappfalsewsmainus)
## Testing
I tested it with Postman, seems fine to me.

1. Run code file in WSL
2. Find WSL hostname using `hostname -I`
3. Chuck it into Postman: `ws://WSL_IP:9001`
4. It works: ![postman](image.png)