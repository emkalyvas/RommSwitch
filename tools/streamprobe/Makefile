# Builds streamprobe from RommSwitch's own sources (run inside the Dockerfile's image).
ROOT := ../..
SRCS := probe.cpp \
        $(ROOT)/source/core/ServerUrl.cpp $(ROOT)/source/core/Models.cpp $(ROOT)/source/core/Pairing.cpp \
        $(ROOT)/source/core/Dates.cpp $(ROOT)/source/core/Cores.cpp $(ROOT)/source/core/StreamSession.cpp \
        $(ROOT)/source/core/WebSocket.cpp $(ROOT)/source/core/Selkies.cpp \
        $(ROOT)/source/net/Http.cpp $(ROOT)/source/romm/RommClient.cpp $(ROOT)/source/romm/Library.cpp \
        $(ROOT)/source/stream/WsConnection.cpp
OUT := $(ROOT)/build-tests/streamprobe

$(OUT): $(SRCS)
	@mkdir -p $(dir $(OUT))
	g++ -std=gnu++17 -O2 -Wall -I$(ROOT)/source -I$(ROOT)/lib $(SRCS) -o $@ \
	  $$(pkg-config --cflags --libs libcurl libavcodec libavutil libswscale opus) -pthread
