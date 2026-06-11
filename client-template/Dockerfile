FROM ubuntu:24.04 AS preprocess
WORKDIR /miningbots-client

COPY . .
RUN rm -rf Dockerfile config/ certs/ startup.sh

FROM ubuntu:24.04 AS builder

SHELL ["/bin/sh", "-c"]
WORKDIR /miningbots-client/
RUN apt-get update && apt-get install --no-install-recommends build-essential -y
RUN apt-get install cmake \
    libboost-program-options-dev \
    nlohmann-json3-dev \
    make \
    gcc \
    g++ \
    ninja-build\
    zlib1g-dev \
    libssl-dev \
    libssl3 \
    ca-certificates \
    git \
    wget \
    curl -y

COPY --from=preprocess /miningbots-client .
RUN mkdir -p build-dir/log && touch ./build-dir/log/configure.log ./build-dir/log/compile.log ./build-dir/log/server.log && \
cmake -DCMAKE_BUILD_TYPE:STRING=Release -DCMAKE_C_COMPILER:FILEPATH=gcc -DCMAKE_CXX_COMPILER:FILEPATH=g++ --no-warn-unused-cli \
      -S . -B ./build-dir 2>&1 | tee -a ./build-dir/log/configure.log && \
cd build-dir/ && \
cmake --build . --config Release --target mb-client -j 10 -- 2>&1 | tee ./log/compile.log
#remove files
RUN cd build-dir/ && \
rm -rf CMakeFiles Makefile CTestTestfile.cmake CPackConfig.cmake CPackSourceConfig.cmake CMakeCache.txt cmake_install.cmake 'server-tests[1]_include.cmake' compile_commands.json && \
find . -name '*.a' -exec rm -f {} + && \
cd _deps && \
rm -rf *-src/ && \
for builddir in *-build/ *-subbuild/; do [ -d "$builddir" ] && find "./$builddir" -mindepth 1 -maxdepth 1 -type f ! -name '*.so*' -exec rm -rf {} +; done

#sudo network create -d bridge miningbots
#sudo docker pull stonkmem/miningbots-server:2.0
#sudo docker run -itd --network miningbots --name Container1 -p 9005:9003 --rm stonkmem/miningbots-server:2.0 && touch ContainerProgress.log && sudo docker logs --follow --details Container1 | tee ContainerProgress.log

FROM ubuntu:24.04 AS miningbots-client
EXPOSE 9001 9002 9003 9004 9005

WORKDIR /miningbots-client
RUN apt-get update && apt-get install --no-install-recommends vim openssl wget curl ca-certificates -y && \
apt-get clean && rm -rf /var/lib/apt/lists/*
COPY ./config ./config
COPY ./certs ./certs
COPY ./startup.sh .
RUN chmod +x startup.sh
COPY --from=builder /miningbots-client/build-dir ./build-dir

#Docker defaults to /bin/sh
ENTRYPOINT []
CMD [ "/bin/bash","./startup.sh" ]
