/*
 * Copyright (C) 2020 The Android Open Source Project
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
#include <chrono>
#include <cstdlib>
#include <functional>
#include <iostream>
#include <ratio>
#include <sstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

static constexpr char VERSION[] = "0";

// Self-contained class for reporting execution times.
class Timer {
    using time_point = std::chrono::time_point<std::chrono::high_resolution_clock>;
    using time_unit = std::chrono::duration<double, std::milli>;

    struct Result {
        std::string workload;
        time_unit exec_time;
        Result(const std::string& workload, const time_unit& exec_time)
            : workload(workload), exec_time(exec_time) {}
    };

    static constexpr char TIME_UNIT[] = "ms";
    static constexpr char VERSION[] = "0";
    std::vector<Result> results;
    time_point reset_time;

  public:
    Timer() { reset(); }

    void reset() { reset_time = std::chrono::high_resolution_clock::now(); }

    void store_result(const std::string& workload) {
        auto elapsed = std::chrono::high_resolution_clock::now() - reset_time;
        results.emplace_back(workload, std::chrono::duration_cast<time_unit>(elapsed));
    }

    void report_results() {
        for (const Result& result : results)
            std::cout << VERSION << ";" << result.workload << ";" << result.exec_time.count() << ";"
                      << TIME_UNIT << std::endl;
    }
};

struct Command {
    static constexpr char CREATE[] = "create";
    static constexpr char DELETE[] = "delete";
    static constexpr char MOVE[] = "move";
    static constexpr char HARDLINK[] = "hardlink";
    static constexpr char SYMLINK[] = "symlink";
    std::string workload;
    std::string from_dir;
    std::string to_dir;
    bool drop_state;
    int n_file;

    Command() { reset(); }

    std::string to_string() const {
        std::stringstream string_repr;
        string_repr << "Command {\n";
        string_repr << "\t.workload = " << workload << ",\n";
        string_repr << "\t.from_dir = " << from_dir << ",\n";
        string_repr << "\t.to_dir = " << to_dir << ",\n";
        string_repr << "\t.drop_state = " << drop_state << ",\n";
        string_repr << "\t.n_file = " << n_file << "\n";
        string_repr << "}\n";
        return string_repr.str();
    }

    void reset() {
        workload = "";
        from_dir = to_dir = "./";
        drop_state = true;
        n_file = 0;
    }
};

void print_version() {
    std::cout << VERSION << std::endl;
}

void print_commands(const std::vector<Command>& commands) {
    for (const Command& command : commands) std::cout << command.to_string();
}

void usage(std::ostream& ostr, const std::string& command) {
    ostr << "Usage: " << command << " [global_options] {[workload_options] -w WORKLOAD_T}\n";
    ostr << "WORKLOAD_T = {" << Command::CREATE << ", " << Command::DELETE << ", " << Command::MOVE
         << ", " << Command::HARDLINK << ", " << Command::SYMLINK << "}\n";
    ostr << "Global options\n";
    ostr << "\t-v: Print version.\n";
    ostr << "\t-p: Print parsed workloads and exit.\n";
    ostr << "Workload options\n";
    ostr << "\t-d DIR\t\t: Work directory for " << Command::CREATE << "/" << Command::DELETE
         << " (default './').\n";
    ostr << "\t-f FROM-DIR\t: Source directory for " << Command::MOVE << "/" << Command::SYMLINK
         << "/" << Command::HARDLINK << " (default './').\n";
    ostr << "\t-t TO-DIR\t: Destination directory for " << Command::MOVE << "/" << Command::SYMLINK
         << "/" << Command::HARDLINK << " (default './').\n";
    ostr << "\t-n N_FILES\t: Number of files to create/delete etc. (default 0).\n";
    ostr << "\t-s\t\t: Do not drop state (caches) before running the workload (default false).\n";
    ostr << "NOTE: -w WORKLOAD_T defines a new command and must come after its workload_options."
         << std::endl;
}

void drop_state() {
    // Drop inode/dentry/page caches.
    std::system("sync; echo 3 > /proc/sys/vm/drop_caches");
}

static constexpr int OPEN_DIR_FLAGS = O_RDONLY | O_DIRECTORY | O_PATH | O_CLOEXEC;

bool create_files(const std::string& dir, int n_file) {
    int dir_fd = open(dir.c_str(), OPEN_DIR_FLAGS);
    if (dir_fd == -1) {
        return false;
    }

    std::string base_name = "file";
    for (int i = 0; i < n_file; i++) {
        std::string file_name = base_name + std::to_string(i);
        int fd = openat(dir_fd, file_name.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0777);
        close(fd);
    }

    close(dir_fd);
    return true;
}

bool delete_files(const std::string& dir, int n_file) {
    int dir_fd = open(dir.c_str(), OPEN_DIR_FLAGS);
    if (dir_fd == -1) {
        return false;
    }

    std::string base_name = "file";
    for (int i = 0; i < n_file; i++) {
        std::string file_name = base_name + std::to_string(i);
        unlinkat(dir_fd, file_name.c_str(), 0);
    }

    close(dir_fd);
    return true;
}

bool move_files(const std::string& from_dir, const std::string& to_dir, int n_file) {
    int from_dir_fd = open(from_dir.c_str(), OPEN_DIR_FLAGS);
    int to_dir_fd = open(to_dir.c_str(), OPEN_DIR_FLAGS);
    if (from_dir_fd == -1 || to_dir_fd == -1) {
        return false;
    }

    std::string base_name = "file";
    for (int i = 0; i < n_file; i++) {
        std::string file_name = base_name + std::to_string(i);
        renameat(from_dir_fd, file_name.c_str(), to_dir_fd, file_name.c_str());
    }

    close(from_dir_fd);
    close(from_dir_fd);
    return true;
}

bool hardlink_files(const std::string& from_dir, const std::string& to_dir, int n_file) {
    int from_dir_fd = open(from_dir.c_str(), OPEN_DIR_FLAGS);
    int to_dir_fd = open(to_dir.c_str(), OPEN_DIR_FLAGS);
    if (from_dir_fd == -1 || to_dir_fd == -1) {
        return false;
    }

    std::string base_name = "file";
    for (int i = 0; i < n_file; i++) {
        std::string file_name = base_name + std::to_string(i);
        linkat(from_dir_fd, file_name.c_str(), to_dir_fd, file_name.c_str(), 0);
    }

    close(from_dir_fd);
    close(to_dir_fd);
    return true;
}

bool symlink_files(std::string from_dir, const std::string& to_dir, int n_file) {
    if (from_dir.back() != '/') from_dir.push_back('/');
    int to_dir_fd = open(to_dir.c_str(), OPEN_DIR_FLAGS);
    if (to_dir_fd == -1) {
        return false;
    }

    std::string base_name = "file";
    for (int i = 0; i < n_file; i++) {
        std::string file_name = base_name + std::to_string(i);
        std::string file_path = from_dir + file_name;
        symlinkat(file_path.c_str(), to_dir_fd, file_name.c_str());
    }

    close(to_dir_fd);
    return true;
}

void create_workload(Timer* timer, const Command& command) {
    if (command.drop_state) drop_state();
    timer->reset();
    create_files(command.from_dir, command.n_file);
    timer->store_result(command.workload);

    delete_files(command.from_dir, command.n_file);
}

void delete_workload(Timer* timer, const Command& command) {
    if (!create_files(command.from_dir, command.n_file)) return;

    if (command.drop_state) drop_state();
    timer->reset();
    delete_files(command.from_dir, command.n_file);
    timer->store_result(command.workload);
}

void move_workload(Timer* timer, const Command& command) {
    if (!create_files(command.from_dir, command.n_file)) return;

    if (command.drop_state) drop_state();
    timer->reset();
    move_files(command.from_dir, command.to_dir, command.n_file);
    timer->store_result(command.workload);

    delete_files(command.to_dir, command.n_file);
}

void hardlink_workload(Timer* timer, const Command& command) {
    if (!create_files(command.from_dir, command.n_file)) return;

    if (command.drop_state) drop_state();
    timer->reset();
    hardlink_files(command.from_dir, command.to_dir, command.n_file);
    timer->store_result(command.workload);

    delete_files(command.from_dir, command.n_file);
    delete_files(command.to_dir, command.n_file);
}

void symlink_workload(Timer* timer, const Command& command) {
    if (!create_files(command.from_dir, command.n_file)) return;

    if (command.drop_state) drop_state();
    timer->reset();
    symlink_files(command.from_dir, command.to_dir, command.n_file);
    timer->store_result(command.workload);

    delete_files(command.to_dir, command.n_file);
    delete_files(command.from_dir, command.n_file);
}

using workload_executor_t = std::function<void(Timer*, const Command&)>;

std::unordered_map<std::string, workload_executor_t> executors = {
        {Command::CREATE, create_workload},
        {Command::DELETE, delete_workload},
        {Command::MOVE, move_workload},
        {Command::HARDLINK, hardlink_workload},
        {Command::SYMLINK, symlink_workload}};

int main(int argc, char** argv) {
    std::vector<Command> commands;
    Command command;
    int opt;

    while ((opt = getopt(argc, argv, "hvpsw:d:f:t:n:")) != -1) {
        switch (opt) {
            case 'h':
                usage(std::cout, argv[0]);
                return EXIT_SUCCESS;
            case 'v':
                print_version();
                return EXIT_SUCCESS;
            case 'p':
                print_commands(commands);
                return EXIT_SUCCESS;
            case 'w':
                command.workload = optarg;
                commands.push_back(command);
                command.reset();
                break;
            case 'd':
            case 'f':
                command.from_dir = optarg;
                break;
            case 't':
                command.to_dir = optarg;
                break;
            case 'n':
                command.n_file = std::stoi(optarg);
                break;
            case 's':
                command.drop_state = false;
                break;
            default:
                usage(std::cerr, argv[0]);
                return EXIT_FAILURE;
        }
    }

    Timer timer;
    for (const Command& command : commands) {
        auto executor = executors.find(command.workload);
        if (executor == executors.end()) continue;
        executor->second(&timer, command);
    }
    timer.report_results();

    return EXIT_SUCCESS;
}
