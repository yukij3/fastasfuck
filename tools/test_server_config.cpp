#include "common/check.hpp"
#include "common/log.hpp"
#include "serve/server_config.hpp"

#include <unistd.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using namespace strix;
namespace fs = std::filesystem;

struct TempDir {
    std::string path;
    explicit TempDir(const std::string &tag) {
        path = "/var/tmp/strix_test_cfg_" + tag + "_" + std::to_string((long long)::getpid());
        std::error_code ec;
        fs::remove_all(path, ec);
        fs::create_directories(path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

void write_file_str(const std::string &p, const std::string &body) {
    std::ofstream f(p);
    STRIX_CHECK(f.good(), "failed to write ", p);
    f << body;
}

void test_multi_config_merge_and_precedence() {
    TempDir dir("merge");
    const std::string base = dir.path + "/base.conf";
    const std::string over = dir.path + "/my.conf";
    write_file_str(base, "port = 5300\ntotal-slots = 4\nprompt-cache = on\n");
    write_file_str(over, "port = 5399\nprompt-cache = ram\n");

    ServerSettings s(fastasfuck_server_options("/tmp/models"));
    s.load({"--config", base, "--config", over, "--total-slots", "2"});

    STRIX_CHECK(s.config_paths().size() == 2, "expected 2 config paths");
    STRIX_CHECK(s.integer("port") == 5399, "second --config must override first");
    STRIX_CHECK(s.text("prompt-cache") == "ram", "second --config must override prompt-cache");
    STRIX_CHECK(s.integer("total-slots") == 2, "CLI flag must override all config files");

    STRIX_CHECK(s.setting("port").source == "my.conf:1", "expected basename:line source for my.conf");
    STRIX_CHECK(s.setting("total-slots").source == "flag", "expected flag source for CLI override");
    std::printf("  [PASS] test_multi_config_merge_and_precedence\n");
}

void test_per_file_duplicate_still_fails() {
    TempDir dir("dup");
    const std::string bad = dir.path + "/dup.conf";
    write_file_str(bad, "port = 5300\nport = 5301\n");

    ServerSettings s(fastasfuck_server_options("/tmp/models"));
    bool threw = false;
    try {
        s.load({"--config", bad});
    } catch (const std::exception &ex) {
        threw = std::string(ex.what()).find("duplicate key") != std::string::npos;
    }
    STRIX_CHECK(threw, "duplicate key within a single config file must still throw");
    std::printf("  [PASS] test_per_file_duplicate_still_fails\n");
}

// log-format goes through the same table as log-level: a default, a file key, a flag, and startup's parse naming
// the choices.
void test_log_format_option() {
    TempDir dir("logfmt");
    const std::string conf = dir.path + "/log.conf";
    write_file_str(conf, "log-level = debug\nlog-format = json\n");

    ServerSettings d(fastasfuck_server_options("/tmp/models"));
    d.load({});
    STRIX_CHECK(d.text("log-format") == "text" && d.setting("log-format").source == "default", "log-format defaults to text");
    STRIX_CHECK(parse_log_format(d.text("log-format")) == LogFormat::Text, "the default parses");

    ServerSettings f(fastasfuck_server_options("/tmp/models"));
    f.load({"--config", conf});
    STRIX_CHECK(f.text("log-format") == "json" && f.setting("log-format").source == "log.conf:2", "log-format from a file");
    STRIX_CHECK(parse_log_format(f.text("log-format")) == LogFormat::Json, "json parses");
    STRIX_CHECK(parse_log_level(f.text("log-level")) == LogLevel::Debug, "log-level from the same file");

    ServerSettings c(fastasfuck_server_options("/tmp/models"));
    c.load({"--config", conf, "--log-format", "text"});
    STRIX_CHECK(c.text("log-format") == "text" && c.setting("log-format").source == "flag", "the flag overrides the file");

    ServerSettings bad(fastasfuck_server_options("/tmp/models"));
    bad.load({"--log-format", "xml"});
    bool threw = false;
    try {
        parse_log_format(bad.text("log-format"));
    } catch (const std::exception &ex) {
        threw = std::string(ex.what()).find("expected text or json") != std::string::npos;
    }
    STRIX_CHECK(threw, "an unknown log-format fails startup naming the choices");
    STRIX_CHECK(c.usage("fastasfuck_server").find("--log-format TEXT  (default text)") != std::string::npos,
                "--help lists log-format");
    std::printf("  [PASS] test_log_format_option\n");
}

// Secrets never reach the startup config lines: the API key is masked, and any option named like a credential must
// be too (a new one fails here until config_option_secret knows it).
void test_secret_options() {
    STRIX_CHECK(config_option_secret("api-key"), "api-key is a secret");
    STRIX_CHECK(!config_option_secret("model-id"), "model-id is not");
    for (const ConfigOption &o : fastasfuck_server_options("/tmp/models")) {
        const std::string &n = o.name;
        const bool looks = n.find("key") != std::string::npos || n.find("token") != std::string::npos ||
                           n.find("secret") != std::string::npos || n.find("password") != std::string::npos;
        // Token counts ("...-tokens"), paths ("tokenizer") and switches are not credentials.
        using K = ConfigOption::Kind;
        const bool plain = o.kind == K::Int || o.kind == K::Number || o.kind == K::Path || o.kind == K::OnOff;
        STRIX_CHECK(!looks || plain || config_option_secret(n), "option '", n, "' looks like a credential: ",
                    "add it to config_option_secret");
    }
    std::printf("  [PASS] test_secret_options\n");
}

}  // namespace

int main() {
    std::printf("Running server config tests...\n");
    test_multi_config_merge_and_precedence();
    test_per_file_duplicate_still_fails();
    test_log_format_option();
    test_secret_options();
    std::printf("All server config tests passed!\n");
    return 0;
}
