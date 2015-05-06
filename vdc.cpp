/*
 * Copyright (C) 2008 The Android Open Source Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */

#include <sstream>

#include <limits.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <unistd.h>

#include <cutils/sockets.h>
#include <private/android_filesystem_config.h>

static const int timeout_ms = 10000;
static const int only_sequence_no = 0;

static void usage(char *progname);
static int do_monitor(int sock, bool stop_after_cmd);
static int do_cmd(int sock, int argc, char **argv);

int main(int argc, char **argv) {
    int sock;
    int wait_for_socket;
    char *progname;

    progname = argv[0];

    wait_for_socket = argc > 1 && strcmp(argv[1], "--wait") == 0;
    if(wait_for_socket) {
        argv++;
        argc--;
    }

    if(argc < 2) {
        usage(progname);
        exit(5);
    }

    while ((sock = socket_local_client("vold",
                                 ANDROID_SOCKET_NAMESPACE_RESERVED,
                                 SOCK_STREAM)) < 0) {
        if(!wait_for_socket) {
            fprintf(stderr, "Error connecting (%s)\n", strerror(errno));
            exit(4);
        } else {
            sleep(1);
        }
    }

    if (!strcmp(argv[1], "monitor")) {
        exit(do_monitor(sock, false));
    } else {
        exit(do_cmd(sock, argc, argv));
    }
}

static int do_cmd(int sock, int argc, char **argv) {
    std::stringstream ss;
    ss << only_sequence_no;

    for (int i = 1; i < argc; i++) {
        if (!strchr(argv[i], ' ')) {
            ss << " " << argv[i];
        } else {
            ss << " \"" << argv[i] << "\"";
        }
    }

    
    auto final_cmd = ss.str();
    auto rc = write(sock, final_cmd.c_str(), final_cmd.size() + 1);
    if (rc != (ssize_t) (final_cmd.size() + 1)) {
        if (rc < 0) {
            perror("write");
            return errno;
        } else {
            fprintf(stderr, "Short write, should be %lu was %ld\n",
                final_cmd.size() +1, rc);
            return -1;
        }
    }

    return do_monitor(sock, true);
}

// Read the digits at the beginning of msgp into an integer and advance the
// pointer past them. Return -1 if there are no digits, or if the character
// after is neither a null nor a space, otherwise return 0.
// Parameters:
// msgp: reference to start of digits, advanced to first non-digit
// out: reference in which to write integer read
// returns 0 on success or -1 on failure.
static int read_msg_int(char *&msgp, int &out) {
    // No prefix, numbers only
    if (!isdigit(*msgp)) {
        return -1;
    }
    long res = strtol(msgp, &msgp, 10);
    if (*msgp != '\0' && *msgp != ' ') {
        return -1;
    }
    if (res < 0 || res > INT_MAX) {
        return -1;
    }
    out = (int) res;
    return 0;
}

static int do_monitor(int sock, bool stop_after_cmd) {
    if (!stop_after_cmd)
        puts("[Connected to Vold]");

    char buffer[4096];
    char *bufp = buffer;
    while (true) {
        // Invariant: bufp points into buffer, and there are no nulls
        // in the half-open interval between them
        struct pollfd poll_sock = {sock, POLLIN, 0};

        int rc = poll(&poll_sock, 1, timeout_ms);
        if (rc < 0) {
            fprintf(stderr, "Error in poll %s\n", strerror(errno));
            return -1;
        }
        if (!(poll_sock.revents & POLLIN)) {
            fprintf(stderr, "[TIMEOUT]\n");
            return ETIMEDOUT;
        }

        rc = read(sock, bufp, buffer + sizeof(buffer) - bufp);
        if (rc <= 0) {
            if (rc == 0) {
                fprintf(stderr, "Zero sized response from vold - did it crash?\n");
                return ECONNRESET;
            } else {
                fprintf(stderr, "Error reading data (%s)\n", strerror(errno));
                return errno;
            }
        }
        char *p = bufp;
        bufp += rc;
        char *msg_start = buffer;
        for (; p < bufp; p++) {
            // Invariant: there are no nulls in the half-open interval between
            // msg_start and p
            if (*p != '\0') {
                continue;
            }
            char *this_msg = msg_start;
            // prepare to process the next message
            msg_start = p + 1;
            if (!stop_after_cmd) {
                puts(this_msg);
                continue;
            }
            char *msgp = this_msg;
            int code;
            if (read_msg_int(msgp, code) < 0) {
                fprintf(stderr, "Can't parse code from message: %.30s\n",
                    this_msg);
                return -1;
            }
            if (code >= 600 || code < 700) {
                // Unsolicited message, skip
                continue;
            }
            if (*msgp != ' ') {
                fprintf(stderr, "Message ends at code: %.30s\n", this_msg);
                return -1;
            }
            msgp++;
            int sequence;
            if (read_msg_int(msgp, sequence) < 0) {
                fprintf(stderr, "Can't parse sequence number from message: %.30s\n",
                    this_msg);
                return -1;
            }
            if (sequence != only_sequence_no) {
                fprintf(stderr, "Unexpected sequence number in message: %.30s\n",
                    this_msg);
                return -1;
            }
            // This is the message we've been waiting for.
            puts(this_msg);
            return (code >= 200 && code < 300) ? 0 : -1;
        }
        memmove(buffer, msg_start, bufp - msg_start);
        bufp -= msg_start - buffer;
        if (bufp == buffer + sizeof(buffer)) {
            fprintf(stderr, "Too large a response from vold\n");
            fprintf(stderr, "%.70s...\n", buffer);
            return -1;
        }
    }
}

static void usage(char *progname) {
    fprintf(stderr,
            "Usage: %s [--wait] <monitor>|<cmd> [arg1] [arg2...]\n", progname);
 }
