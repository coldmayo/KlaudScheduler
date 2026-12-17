CC := gcc
CFLAGS := -Wall -lm

SRC := src
INCLUDE := includes

GEN_NODES_SRCS := $(SRC)/nodes_list_main.c $(SRC)/nodes_list.c $(SRC)/cJSON.c $(SRC)/utils.c $(SRC)/logger.c
GEN_NODES_HDRS := $(INCLUDE)/nodes_list.h $(INCLUDE)/types.h $(INCLUDE)/utils.h $(INCLUDE)/logger.h
DISPATCH_SRCS := $(SRC)/dispatch.c $(SRC)/share.c $(SRC)/current_jobs.c $(SRC)/nodes_list.c $(SRC)/cJSON.c $(SRC)/utils.c $(SRC)/node_status.c $(SRC)/logger.c $(SRC)/user_data.c $(SRC)/place_policy.c
DISPATCH_HDRS := $(INCLUDE)/share.h $(INCLUDE)/current_jobs.h $(INCLUDE)/nodes_list.h $(INCLUDE)/types.h $(INCLUDE)/logger.h $(INCLUDE)/user_data.h $(INCLUDE)/place_policy.h
MAIN_SRCS := $(SRC)/main.c $(SRC)/current_jobs.c $(SRC)/cJSON.c $(SRC)/utils.c $(SRC)/klaud_files.c $(SRC)/logger.c $(SRC)/user_data.c $(SRC)/share.c
MAIN_HDRS := $(INCLUDE)/current_jobs.h $(INCLUDE)/types.h $(INCLUDE)/utils.h $(INCLUDE)/klaud_files.h $(INCLUDE)/logger.h $(INCLUDE)/share.h $(SRC)/user_data.c
KTRACK_SRCS := $(SRC)/ktrack.c $(SRC)/utils.c $(SRC)/cJSON.c $(SRC)/logger.c
KTRACK_HDRS := $(SRC)/cJSON.h $(INCLUDE)/utils.h $(INCLUDE)/logger.h
KCANCEL_SRCS := $(SRC)/kcancel.c $(SRC)/utils.c $(SRC)/current_jobs.c $(SRC)/cJSON.c $(SRC)/logger.c $(SRC)/share.c $(SRC)/user_data.c
KCANCEL_HDRS := $(INCLUDE)/utils.h $(INCLUDE)/current_jobs.h $(INCLUDE)/types.h $(INCLUDE)/logger.h $(INCLUDE)/share.h $(INCLUDE)/user_data.h
KMANAGE_SRCS := $(SRC)/kmanage.c $(SRC)/utils.c $(SRC)/cJSON.c $(SRC)/node_status.c $(SRC)/logger.c
KMANAGE_HDRS := $(INCLUDE)/utils.h $(SRC)/cJSON.h $(INCLUDE)/node_status.h $(INCLUDE)/logger.h

all: get-nodes dispatch klaudrun ktrack kcancel kmanage

kmanage: $(KMANAGE_SRCS) $(KMANAGE_HDRS)
	$(CC) $(CFLAGS) -o kmanage $(KMANAGE_SRCS) -lncurses
	@cp kmanage ~/.local/bin/kmanage

get-nodes: $(GEN_NODES_SRCS) $(GEN_NODES_HDRS)
	$(CC) $(CFLAGS) -o get-nodes $(GEN_NODES_SRCS)
	@cp get-nodes ~/.local/bin/get-nodes

dispatch: $(DISPATCH_SRCS) $(DISPATCH_HDRS)
	$(CC) $(CFLAGS) -o dispatch $(DISPATCH_SRCS)
	@cp dispatch ~/.local/bin/dispatch

klaudrun: $(MAIN_SRCS) $(MAIN_HDRS)
	$(CC) $(CFLAGS) -o klaudrun $(MAIN_SRCS)
	@cp klaudrun ~/.local/bin/klaudrun
	
ktrack: $(KTRACK_SRCS) $(KTRACK_HDRS)
	$(CC) $(CFLAGS) -o ktrack $(KTRACK_SRCS)
	@cp ktrack ~/.local/bin/ktrack

kcancel: $(KCANCEL_SRCS) $(KCANCEL_HDRS)
	$(CC) $(CFLAGS) -o kcancel $(KCANCEL_SRCS)
	@cp kcancel ~/.local/bin/kcancel

global:
	@cp get-nodes dispatch klaudrun ktrack kcancel ~/.local/bin/
	@sudo cp get-nodes dispatch klaudrun ktrack kcancel /usr/local/bin/
run_dispatch:
	./dispatch

run_nodes:
	./get-nodes

debug:
	$(CC) -g -o dispatch $(DISPATCH_SRCS)
	gdb ./dispatch

clean:
	rm -f get-nodes dispatch klaudrun ktrack kcancel
