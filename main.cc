/* SPDX-License-Identifier: GPL-2.0 */

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>

#include <getopt.h>

namespace {

    /**
     * This simplifies the usage of std::array, as one does not have
     * to specifiy the array size:
     * <code>
     * -  auto const foo = std::array<std::string, 3>{{"foo", "bar", "baz"}};
     * +  auto const foo = gul14::array_of<std::string>("foo", "bar", "baz");
     * </code>
     * \Note: This is taken from DXVK project, authored by Joshua Ashton
     */
    template <typename V, typename... T>
    constexpr std::array<V, sizeof...(T)> array_of(T&&... t) {
           return {{ std::forward<T>(t)... }};
    }


    /**
     * Test if a container contains a specfic entry
     */
    template<typename ContainerType>
    bool contains(ContainerType const& c, std::string const& item) {
        return std::find(c.begin(), c.end(), item) != c.end();
    }


    std::string trim(std::string const& str) {
        auto const start = std::find_if_not(str.begin(), str.end(), ::isspace);
        auto const end = std::find_if_not(str.rbegin(), str.rend(), ::isspace).base();
        return (start < end) ? std::string(start, end) : std::string();
    }


    std::optional<std::pair<std::string, std::string>> split(std::string const& line, char const seperator = '=')
    {
        size_t const path_seperator_pos = line.find(seperator);
        if (path_seperator_pos == std::string::npos)
            return {};
        auto const key = trim(line.substr(0, path_seperator_pos));
        auto const value = trim(line.substr(path_seperator_pos + 1));
        return std::make_pair(key, value);
    }


    template<typename KeyValue>
    void parse_line(std::string const& line, KeyValue& paths, KeyValue& options)
    {
        auto const first_seperator = line.find_first_of("=:");
        if (first_seperator == std::string::npos) // no line of interesst
            return;

        auto const is_path = line[first_seperator] == '=';
        auto const pair = split(line, is_path ? '=' : ':');
        if (not pair.has_value())
            return;

        if (is_path)
            paths.insert(pair.value());
        else
            options.insert(pair.value());
    }


    template<typename KeyValue>
    void merge_private(KeyValue& compiler_options)
    {
        for (auto iter = compiler_options.begin(); iter != compiler_options.end(); ++iter) {
            auto const& key = iter->first;
            auto const private_pos = key.rfind(".private");
            if (private_pos == std::string::npos) {
                ++iter;
                continue;
            }

            // we have an .private entry, so we search for the non-private
            auto const base_key = key.substr(0, private_pos);
            // did we find one, then append
            if (auto non_private = compiler_options.find(base_key); non_private != compiler_options.end())
                non_private->second += " " + iter->second;
            else // otherwise we have to create a new entry
                compiler_options[base_key] = iter->second;
            // in any case we delete the private entry
            iter = compiler_options.erase(iter);
        }
    }


    template<typename KeyValue>
    void remove_rpath(KeyValue& compiler_options)
    {
        for (auto& entry : compiler_options) {
            if (not entry.first.starts_with("Libs"))
                continue;

            auto const& args = entry.second;
            auto const rpath_pos = args.find("rpath");
            if (rpath_pos == std::string::npos)
                continue;

            auto const rpath_start = args.find_last_of(' ', rpath_pos);
            auto const rpath_end = args.find_first_of(' ', rpath_pos);

            auto const pre_rpath = args.substr(0, rpath_start);
            // substr(npos) will segfault
            auto const post_rpath = ((rpath_end == std::string::npos) ? "" : args.substr(rpath_end));

            entry.second = pre_rpath + post_rpath;
        }
    }


    template<typename KeyValue>
    void dump(FILE* f, KeyValue const& container, std::string_view seperator)
    {
        static auto const sorted_keys = array_of<std::string>(
            "prefix", "bindir", "includedir", "libdir",
            "Name", "Description", "URL", "Version", "Requires", "Conflicts", "Cflags", "Libs"
        );

        // first dump everything sorted that should be sorted
        for (auto const& key : sorted_keys) {
            if (auto const entry = container.find(key); entry != container.end())
                fprintf(f, "%s%s%s\n", key.c_str(), seperator.data(), entry->second.c_str());
        }

        // then everything else
        for (const auto& pair : container) {
            if (not contains(sorted_keys, pair.first))
                fprintf(f, "%s%s%s\n", pair.first.c_str(), seperator.data(), pair.second.c_str());
        }
    }


    template<typename KeyValue>
    void dump(FILE* f, KeyValue const& paths, KeyValue const& compiler)
    {
        dump(f, paths, "=");
        fputc('\n', f);
        dump(f, compiler, ": ");
    }


    template<typename KeyValue>
    void write_to_file(std::string const& filename, KeyValue const& paths, KeyValue const& compiler)
    {
        FILE* f = fopen(filename.c_str(), "w");
        if (!f) {
            fprintf(stderr, "Error opening file for writing: %s\n", filename.c_str());
            return;
        }
        dump(f, paths, compiler);
        fclose(f);
    }


    bool getline(FILE* f, std::string& out)
    {
        static constexpr std::size_t chunk = 4096;

        if (!f)
            return false;

        out.clear();
        char buf[chunk];

        while (true) {
            if (!std::fgets(buf, sizeof(buf), f)) {
                // EOF or error. If we already have data, return it as the last line.
                return not out.empty();
            }
            out.append(buf);

            if (auto* nl = static_cast<char*>(std::memchr(buf, '\n', std::strlen(buf))); nl) {
                if (not out.empty() && out.back() == '\n')
                    out.pop_back();
                return true;
            }
        }
    }

}

int main(int argc, char *argv[])
{
    static const struct option long_options[] = {
        { "help", no_argument, nullptr, 'h' },
        { "inline", no_argument, nullptr, 'i' },
        { "merge", no_argument, nullptr, 'm' },
        { "remove-rpath", no_argument, nullptr, 'r' },
        { nullptr, 0, nullptr, 0 }
    };
    bool do_write_source = false;
    bool do_remove_rpath = false;
    bool do_merge_private = false;
    int opt = -1;

    while ((opt = getopt_long(argc, argv, "himr", long_options, nullptr)) != -1) {
        switch (opt) {
        default:
            fprintf(stderr, "Try %s --help' for more information.\n", argv[0]);
            return 1;
        case 'h':
            fprintf(stderr, "Usage: %s [--inline] [--remove-rpath] [--merge] <pkg-config-file>\n", argv[0]);
            return 0;
        case 'i':
            do_write_source = true;
            break;
        case 'm':
            do_merge_private = true;
            break;
        case 'r':
            do_remove_rpath = true;
            break;
        }
    }

    int const remaining_args = (argc - ::optind);
    if (remaining_args != 1) {
        if (remaining_args < 1)
            fprintf(stderr, "Missing pkg-config file name.\n");
        else
            fprintf(stderr, "To many input files given.\n");
        fprintf(stderr, "Usage: %s [--inline] [--remove-rpath] [--merge] <pkg-config-file>\n", argv[0]);
        return 1;
    }

    std::string const filename = argv[::optind];
    FILE* input = fopen(filename.c_str(), "r");
    if (!input) {
        fprintf(stderr, "Unable to open file: %s\n", filename.c_str());
        return 1;
    }

    std::unordered_map<std::string, std::string> pathEntries;
    std::unordered_map<std::string, std::string> compilerEntries;
    std::string line;

    while (getline(input, line)) {
        if (line.empty() or line[0] == '#')
            continue;
        parse_line(line, pathEntries, compilerEntries);
    }

    fclose(input);

    if (do_remove_rpath)
        remove_rpath(compilerEntries);

    if (do_merge_private)
        merge_private(compilerEntries);

    if (do_write_source)
        write_to_file(filename, pathEntries, compilerEntries);
    else
        dump(stdout, pathEntries, compilerEntries);

    return 0;
}
