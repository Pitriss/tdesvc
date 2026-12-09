#include "config.hpp"
#include <sys/stat.h>
#include <unistd.h>

static void check(bool ok, const char *message) {
    if (!ok) throw std::runtime_error(message);
}

static void write_file(const fs::path &path, const std::string &body) {
    std::ofstream out(path);
    if (!out || !(out << body)) throw std::runtime_error("cannot write test definition");
}

static Spec parse(const fs::path &path, const std::string &body) {
    write_file(path, body);
    return load_spec(path);
}

int main() {
    char temp[] = "/tmp/tdesvc-config-XXXXXX";
    char *root = mkdtemp(temp);
    if (!root) return 1;
    try {
        fs::path dir(root);
        fs::create_directories(dir / "bin");
        fs::path helper = dir / "bin/ksystraycmd";
        write_file(helper, "#!/bin/sh\nexit 0\n");
        fs::permissions(helper, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec);
        Env environment{{"PATH", (dir / "bin").string()}};

        auto simple = parse(dir / "simple.service",
            "[Service]\nExecStart=/bin/sleep 10\n");
        check(simple.type == "simple" && simple.tray_mode == "none", "simple defaults changed");
        check(launch_argv(simple, "/home/test", environment) == Strings({"/bin/sleep", "10"}), "simple argv changed");

        auto proxy = parse(dir / "proxy.service",
            "[Service]\nType=desktop\nExecStart=/usr/bin/player --profile \"Quiet Room\"\n"
            "[Tray]\nMode=proxy\nIcon=%h/.local/share/icons/my tray.png\n"
            "WindowMatch=^Player - Quiet Room$\nStartHidden=true\nOnTop=true\n");
        Strings expected{helper.string(), "--hidden", "--window", "^Player - Quiet Room$",
            "--icon", "/home/test/.local/share/icons/my tray.png", "--ownicon", "--ontop",
            "/usr/bin/player", "--profile", "Quiet Room"};
        check(launch_argv(proxy, "/home/test", environment) == expected, "proxy argv or icon handling changed");

        auto visible = parse(dir / "visible.service",
            "[Service]\nType=desktop\nExecStart=/usr/bin/player\n"
            "[Tray]\nMode=proxy\nStartHidden=false\n");
        auto visible_argv = launch_argv(visible, "/home/test", environment);
        check(std::find(visible_argv.begin(), visible_argv.end(), "--hidden") == visible_argv.end(), "StartHidden=false was ignored");

        auto native = parse(dir / "native.service",
            "[Service]\nType=desktop\nExecStart=/usr/bin/player\n[Tray]\nMode=native\n");
        check(launch_argv(native, "/home/test", environment) == Strings({"/usr/bin/player"}), "native tray mode must not wrap the process");

        bool rejected = false;
        try { (void)parse(dir / "invalid-type.service", "[Service]\nExecStart=/bin/true\n[Tray]\nMode=proxy\n"); }
        catch (const std::exception &) { rejected = true; }
        check(rejected, "proxy mode without Type=desktop was accepted");

        rejected = false;
        try { (void)parse(dir / "invalid-setting.service", "[Service]\nExecStart=/bin/true\n[Tray]\nIcon=utilities-terminal\n"); }
        catch (const std::exception &) { rejected = true; }
        check(rejected, "proxy-only tray setting without Mode=proxy was accepted");

        rejected = false;
        try { (void)parse(dir / "invalid-mode.service", "[Service]\nType=desktop\nExecStart=/bin/true\n[Tray]\nMode=tdedocker\n"); }
        catch (const std::exception &) { rejected = true; }
        check(rejected, "unknown tray backend mode was accepted");

        fs::remove_all(dir);
        std::cout << "PASS: desktop types, native tray, ksystraycmd proxy options and icon paths\n";
        return 0;
    } catch (const std::exception &e) {
        fs::remove_all(root);
        std::cerr << e.what() << '\n';
        return 1;
    }
}
