// Build this file unchanged against each tree. Use an isolated working
// directory, prepare the input once, and share those exact bytes across runs.
#include "Exporter.hpp"
#include "HistoryStore.hpp"
#include "MainWindow.hpp"
#include "SessionModel.hpp"
#include "Statistics.hpp"
#include <QApplication>
#include <QCheckBox>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <string_view>

namespace {
using namespace netscope;
using namespace std::chrono_literals;
using Timer = std::chrono::steady_clock;
constexpr int kRecords = 6000;

void require(bool pass, const char* what) {
    if (!pass) throw std::runtime_error(what);
}

double elapsed(Timer::time_point start) {
    return std::chrono::duration<double, std::milli>(Timer::now() - start).count();
}

std::vector<core::ProbeResult> make_samples() {
    const auto now = core::Clock::now();
    std::vector<core::ProbeResult> rows(kRecords);
    int i = 0;
    for (auto& r : rows) {
        r.timestamp = now - std::chrono::milliseconds((kRecords - i) * 50);
        r.host = "127.0.0.1";
        r.port = static_cast<uint16_t>(8080 + i % 4);
        r.target_id = r.host + ":" + std::to_string(r.port);
        r.target_label = "本地诊断 " + std::to_string(i);
        r.path = static_cast<core::ProbePathKind>(i % 3);
        r.actual_path = i % 3 == 0 ? "direct [WinHTTP NO_PROXY, no system proxy inheritance]"
            : i % 3 == 1 ? "http://127.0.0.1:18080 [proxy-side DNS]"
                         : "socks5://127.0.0.1:11080 [proxy-side DNS]";
        r.success = i % 10 != 0;
        r.tcp_connect_ms = (i % 11) + 0.25;
        r.http_status = r.success ? 200 : 0;
        r.http_ttfb_ms = r.success ? (i * 31) % 123 + 0.125 : 5000.0;
        r.total_duration_ms = r.success ? 150 : 5000;
        if (!r.success) r.error = core::make_error(core::ErrorCode::Timeout, "http", "fixture timeout", 10060);
        r.stages.push_back({i % 3 == 0 ? "dns" : "dns_proxy", true, 1, 0, {}});
        if (i % 3 == 0) {
            r.icmp_sent = r.icmp_received = 3;
            r.icmp_rtt_ms = {1., 3., 2.};
            r.stages.push_back({"icmp", true, 6, 0, {}});
        }
        r.stages.push_back({"tcp", true, 12, 0, {}});
        r.stages.push_back({"http", r.success, r.total_duration_ms, *r.http_status, r.error});
        ++i;
    }
    return rows;
}

template<class T>
T* get(QWidget& parent, const char* name) {
    auto* control = parent.findChild<T*>(QString::fromLatin1(name));
    require(control != nullptr, name);
    return control;
}

void benchmark(const storage::HistoryStore& history) {
    QTemporaryDir scratch(QDir::current().absoluteFilePath("scratch-XXXXXX"));
    require(scratch.isValid(), "temporary output");
    const auto dir = std::filesystem::path(scratch.path().toStdWString());
    auto begin = Timer::now();
    auto rows = history.load(24h * 365);
    const double load_ms = elapsed(begin);
    require(rows.size() == kRecords && rows.back().target_label == "本地诊断 5999", "fixture content");

    const auto now = rows.back().timestamp;
    constexpr int group_runs = 30;
    begin = Timer::now();
    for (int i = 0; i < group_runs; ++i) {
        const auto stats = core::compute_stats(rows, 600s, now);
        std::size_t count = 0, success = 0;
        for (const auto& group : stats) {
            count += group.samples;
            success += group.successes;
            require(group.p50_ms && group.p95_ms && *group.p95_ms < 130.0, "latency");
        }
        require(stats.size() == 12 && count == kRecords && success == 5400, "aggregation");
    }
    const double stats_ms = elapsed(begin) / group_runs;

    gui::SessionModel session;
    for (int i = 0; i < 200; ++i) {
        auto r = rows.front();
        r.timestamp = now - std::chrono::milliseconds((200 - i) * 100);
        r.success = true;
        r.error = {};
        r.http_ttfb_ms = (i * 79) % 200 + 0.125;
        session.append(std::move(r));
    }
    constexpr int chart_runs = 250;
    begin = Timer::now();
    for (int i = 0; i < chart_runs; ++i) {
        const auto data = session.chart_series(rows.front().target_id, 300s, now);
        require(data.size() == 1 && data.front().points.size() == 198, "chart count");
        const auto& last = data.front().points.back();
        require(last.p50_ms == 99.625 && std::abs(last.p95_ms - 189.175) < 1e-8, "chart values");
    }
    const double chart_ms = elapsed(begin) / chart_runs;

    const auto file = dir / "report.json";
    begin = Timer::now();
    const auto exported = storage::export_json(rows, file);
    const double export_ms = elapsed(begin);
    require(exported.ok(), "JSON output");
    {
        QFile report(QString::fromStdWString(file.wstring()));
        require(report.open(QIODevice::ReadOnly), "read JSON");
        const auto document = storage::Json::parse(report.readAll().toStdString());
        require(document && document->as_object().at("results").as_array().size() == kRecords, "JSON count");
    }
    storage::HistoryStore output(dir);
    begin = Timer::now();
    const auto appended = output.append_batch(rows);
    const double append_ms = elapsed(begin);
    require(appended.ok() && output.load(24h * 365).size() == kRecords, "history round trip");

    begin = Timer::now();
    gui::MainWindow window;
    const double construct_ms = elapsed(begin);
    window.resize(1440, 900);
    get<QCheckBox>(window, "reduceMotion")->setChecked(true);
    window.show();
    auto* snapshot = get<QScrollArea>(window, "snapshotDetail");
    begin = Timer::now();
    while (!snapshot->widget() && elapsed(begin) < 5000) QApplication::processEvents();
    require(snapshot->widget(), "initial snapshot");
    QEventLoop settle;
    QTimer::singleShot(200, &settle, &QEventLoop::quit);
    settle.exec();
    auto* page = get<QPushButton>(window, "nav3");
    auto* table = get<QTableWidget>(window, "historyTable");
    auto* count = get<QLabel>(window, "historyCount");
    require(table->rowCount() == 0, "fresh history page");
    begin = Timer::now();
    page->click();
    const double click_ms = elapsed(begin);
    QEventLoop ready;
    QTimer poll;
    poll.setTimerType(Qt::PreciseTimer);
    QObject::connect(&poll, &QTimer::timeout, &ready, [&] {
        if (table->rowCount() == 300 && count->text() == QStringLiteral("6000 条")) ready.quit();
    });
    poll.start(1);
    QTimer::singleShot(10000, &ready, &QEventLoop::quit);
    // Give both implementations an event-loop turn, including synchronous
    // loads, and measure through the repaint of the populated viewport.
    ready.exec();
    table->viewport()->repaint();
    const double ready_ms = elapsed(begin);
    require(table->rowCount() == 300 && table->item(0, 1)->text() == QStringLiteral("本地诊断 5999") &&
            count->text() == QStringLiteral("6000 条"), "history binding");
    std::cout << std::fixed << std::setprecision(6) << "BENCH "
              << load_ms << ' ' << stats_ms << ' ' << chart_ms << ' ' << export_ms << ' ' << append_ms
              << ' ' << construct_ms << ' ' << click_ms << ' ' << ready_ms << '\n';
}
} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_FONTDIR", qgetenv("WINDIR") + "/Fonts");
    qputenv("NETSCOPE_DATA_DIR", "input");
    QApplication app(argc, argv);
    app.setFont(QFont(QStringLiteral("Microsoft YaHei UI"), 9));
    try {
        storage::HistoryStore store("input");
        if (argc == 2 && std::string_view(argv[1]) == "--prepare") {
            require(!std::filesystem::exists("input/history.jsonl"), "use a new working directory");
            require(store.append_batch(make_samples()).ok(), "write fixture");
            return 0;
        }
        benchmark(store);
    } catch (const std::exception& e) {
        std::cerr << "BENCH FAILED " << e.what() << '\n';
        return 1;
    }
    return 0;
}
