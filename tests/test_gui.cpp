#include "MockServer.hpp"
#include "MainWindow.hpp"
#include "Motion.hpp"
#include "Exporter.hpp"
#include "HistoryStore.hpp"
#include "Json.hpp"
#include "SnapshotCards.hpp"
#include "Widgets.hpp"
#include <QAccessible>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDir>
#include <QDialog>
#include <QFileInfo>
#include <QFile>
#include <QHeaderView>
#include <QMenu>
#include <QMouseEvent>
#include <QScrollBar>
#include <QStackedWidget>
#include <QSpinBox>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QTemporaryDir>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace netscope;
using namespace std::chrono_literals;

namespace {
int failures = 0;

void check(bool pass, const char* description) {
    std::cout << (pass ? "PASS " : "FAIL ") << description << std::endl;
    if (!pass) ++failures;
}

void settle(int ms = 0) {
    QEventLoop loop;
    QTimer::singleShot(ms, &loop, &QEventLoop::quit);
    loop.exec();
    QApplication::processEvents();
}

template<class T>
T* get(QObject& root, const QString& id) {
    auto* item = root.findChild<T*>(id);
    if (!item) throw std::runtime_error("missing control: " + id.toStdString());
    return item;
}

void click(QWidget& window, const QString& id) {
    get<QAbstractButton>(window, id)->click();
}

void set_fixture_directory(const QString& path) {
    if (!qputenv("NETSCOPE_DATA_DIR", path.toLocal8Bit()) ||
        storage::default_data_dir() != std::filesystem::path(path.toStdWString())) {
        throw std::runtime_error("isolated history directory unavailable");
    }
}

void inject(gui::MainWindow& window, const core::ProbeResult& result) {
    const auto data = QByteArray::fromStdString(storage::result_to_json(result).dump());
    if (!QMetaObject::invokeMethod(&window, "on_result_ready", Qt::DirectConnection, Q_ARG(QByteArray, data)))
        throw std::runtime_error("result slot");
}

void sample(gui::MainWindow& window, const std::string& target, double ms, int seconds_ago) {
    core::ProbeResult r;
    r.target_id = r.target_label = target;
    r.actual_path = "direct";
    r.success = true;
    r.http_status = 200;
    r.http_ttfb_ms = ms;
    r.timestamp = core::Clock::now() - std::chrono::seconds(seconds_ago);
    inject(window, r);
}


core::SystemSnapshot demo_snapshot() {
    core::SystemSnapshot fixture;
    fixture.adapters.push_back({"Ethernet", "", {"192.0.2.8"}, {"2001:db8::8"}, "AA:BB:CC:**:**:**", true});
    fixture.adapters.push_back({"Wi-Fi", "", {}, {}, "AA:BB:CC:**:**:**", false});
    fixture.routes.push_back({"0.0.0.0/0", "", "192.0.2.1", "Ethernet", 25});
    fixture.dns.push_back({"example.test", {"192.0.2.53", "198.51.100.53"}});
    fixture.proxy.enabled = true;
    fixture.proxy.server_redacted = "127.0.0.1:18080";
    return fixture;
}

bool wait_for(const std::function<bool()>& done, int limit = 4500);

// Wait for the initial read before replacing its panels. A late live result
// must never appear in a preview, even on a slow machine.
void render(gui::MainWindow& window, const QDir& dir) {
    const auto snap = demo_snapshot();
    auto* summary = get<QScrollArea>(window, "snapshotSummary");
    auto* detail = get<QScrollArea>(window, "snapshotDetail");
    if (!wait_for([&] { return summary->widget() && detail->widget(); }))
        throw std::runtime_error("initial snapshot not settled");
    summary->setWidget(gui::build_snapshot_compact(snap, false, summary));
    detail->setWidget(gui::build_snapshot_detail(snap, false, detail));
    summary->widget()->setAutoFillBackground(false);
    detail->widget()->setAutoFillBackground(false);
    const QPointer<QWidget> fixture_summary(summary->widget()), fixture_detail(detail->widget());
    auto save = [&](const QString& name) {
        if (!fixture_summary || !fixture_detail || summary->widget() != fixture_summary ||
            detail->widget() != fixture_detail) throw std::runtime_error("preview fixture replaced");
        if (!window.grab().save(dir.filePath(name + ".png"))) throw std::runtime_error("preview write");
        std::cout << name.toStdString() << " " << window.width() << "x" << window.height() << std::endl;
    };
    window.setProperty("reduceMotion", false);
    window.show();
    settle(245);
    save("intro");
    settle(650);
    save("empty");
    click(window, "advanced");
    settle(310);
    save("config");
    click(window, "advanced");
    for (int i = 0; i < 24; ++i) {
        for (int group = 0; group < 3; ++group) {
            core::ProbeResult r;
            r.target_id = r.target_label = "127.0.0.1:8080";
            const std::string paths[]{"direct [WinHTTP NO_PROXY]", "http://127.0.0.1:18080 [proxy-side DNS]",
                                      "socks5://127.0.0.1:11080 [proxy-side DNS]"};
            r.actual_path = paths[group];
            r.path = group == 0 ? core::ProbePathKind::Direct :
                group == 1 ? core::ProbePathKind::HttpProxy : core::ProbePathKind::Socks5Proxy;
            r.timestamp = core::Clock::now() - std::chrono::seconds(244 - i * 10);
            r.success = true;
            r.tcp_connect_ms = 1.0 + group;
            r.http_status = group == 1 ? 207 : 200;
            r.http_ttfb_ms = 8.0 + group * 9 + std::sin(i * .9 + group) * 5 + i * .23;
            if (group == 0) {
                r.icmp_sent = r.icmp_received = 3;
                r.icmp_rtt_ms = {2., 2.5, 2.9};
                r.icmp_interpretation = "reachable";
            }
            inject(window, r);
        }
    }
    if (!QMetaObject::invokeMethod(&window, "on_finished", Qt::DirectConnection)) throw std::runtime_error("finish");
    settle(360);
    save("overview");
    click(window, "nav1");
    settle(110);
    save("fold");
    settle(330);
    save("compare");
    click(window, "darkTheme");
    settle(155);
    save("mirror");
    settle(420);
    save("compare-dark");
    for (const auto index : {2, 3, 4, 0}) {
        click(window, QStringLiteral("nav%1").arg(index));
        settle(380);
        save(QStringLiteral("dark-%1").arg(index));
    }
    click(window, "lightTheme");
    settle(500);
    for (const auto index : {2, 3, 4}) {
        click(window, QStringLiteral("nav%1").arg(index));
        settle(380);
        save(QStringLiteral("light-%1").arg(index));
    }
    window.resize(1024, 680);
    for (int i = 0; i < 5; ++i) {
        click(window, QStringLiteral("nav%1").arg(i));
        settle(350);
        save(QStringLiteral("compact-%1").arg(i));
    }
    click(window, "nav0");
    window.resize(1440, 900);
    settle(330);
    click(window, "clearResults");
    settle(170);
    save("particles");
    settle(400);
    save("cleared");
    get<QCheckBox>(window, "reduceMotion")->setChecked(true);
    get<QLineEdit>(window, "target")->clear();
    click(window, "run");
    settle();
    auto* alert = get<QDialog>(window, "warning");
    if (!alert->grab().save(dir.filePath("warning.png"))) throw std::runtime_error("warning preview");
    alert->reject();
    click(window, "nav4");
    click(window, "previewDark");
    bool captured = false;
    QTimer::singleShot(0, &window, [&] {
        auto* confirm = window.findChild<QDialog*>("confirmHistory");
        if (!confirm) return;
        captured = confirm->grab().save(dir.filePath("confirm-dark.png"));
        confirm->reject();
    });
    click(window, "clearHistory");
    if (!captured) throw std::runtime_error("confirmation preview");
}

void regressions(gui::MainWindow& window) {
    auto privacy = demo_snapshot();
    privacy.proxy.server_redacted = "http=192.0.2.99:3128;https=http://user:secret@198.51.100.55:8000";
    const QString masked = gui::snapshot_plain_summary(privacy);
    check(!masked.contains("secret") && !masked.contains("192.0.2.99") && !masked.contains("198.51.100.55"),
          "copied snapshot hides compound proxy addresses and credentials");
    for (int i = 0; i < 4; ++i) {
        sample(window, "127.0.0.1:8080", 3.0 + i, 20 - i * 4);
        sample(window, "127.0.0.1:8081", 166.0 - i, 20 - i * 4);
    }
    settle(400);
    auto* chart = window.findChild<gui::TrendChart*>();
    QComboBox* targets = nullptr;
    for (auto* box : window.findChildren<QComboBox*>()) {
        if (box->isVisible() && box->count() == 2) targets = box;
    }
    for (auto* c : window.findChildren<gui::TrendChart*>()) if (c->isVisible()) chart = c;
    if (!targets || !chart) throw std::runtime_error("visible chart controls");
    const auto before = chart->grab().toImage();
    targets->setCurrentIndex(1);
    settle(400);
    check(before != chart->grab().toImage(), "switching target redraws the active series");

    QList<QPointer<QWidget>> previous;
    for (auto* area : window.findChildren<QScrollArea*>()) {
        if (area->widget()) previous.push_back(area->widget());
    }
    QElapsedTimer clock;
    for (int i = 0; i < 6; ++i) {
        clock.start();
        if (!QMetaObject::invokeMethod(&window, "set_dark_theme", Qt::DirectConnection, Q_ARG(bool, i % 2 == 0)))
            throw std::runtime_error("theme slot");
        std::cout << "theme handler ms=" << clock.nsecsElapsed() / 1000000.0 << std::endl;
        settle(440);
    }
    check(std::all_of(previous.begin(), previous.end(), [](const QPointer<QWidget>& w) { return !w.isNull(); }),
          "theme switch preserves existing snapshot widgets");
}

bool wait_for(const std::function<bool()>& done, int limit) {
    QElapsedTimer elapsed;
    elapsed.start();
    while (!done() && elapsed.elapsed() < limit) settle(10);
    return done();
}

void accessible_toggle(QAbstractButton* button) {
    auto* iface = QAccessible::queryAccessibleInterface(button);
    auto* actions = iface->actionInterface();
    const auto& toggle = QAccessibleActionInterface::toggleAction();
    if (!actions || !actions->actionNames().contains(toggle))
        throw std::runtime_error("missing accessible toggle: " + button->text().toStdString());
    actions->doAction(toggle);
}

void check_accessible_selections(gui::MainWindow& window) {
    auto* reduction = get<QCheckBox>(window, "reduceMotion");
    reduction->setChecked(true);
    auto* pages = get<QStackedWidget>(window, "pages");
    auto* compare = get<QPushButton>(window, "nav1");
    accessible_toggle(compare);
    check(compare->isChecked() && pages->currentIndex() == 1 && get<QLabel>(window, "pageTitle")->text() == "路径对比",
          "accessible navigation changes both the selected button and the page");

    click(window, "nav4");
    auto* dark = get<QPushButton>(window, "darkTheme");
    auto* light_preview = get<QPushButton>(window, "previewLight");
    accessible_toggle(dark);
    check(dark->isChecked() && get<QPushButton>(window, "previewDark")->isChecked() &&
          qApp->palette().color(QPalette::Window) == gui::tokens(true).bg,
          "accessible sidebar selection updates the theme preview and palette");
    accessible_toggle(light_preview);
    check(light_preview->isChecked() && get<QPushButton>(window, "lightTheme")->isChecked() &&
          qApp->palette().color(QPalette::Window) == gui::tokens(false).bg,
          "accessible preview selection updates the sidebar and palette");

    auto* overview = get<gui::TrendChart>(window, "overviewChart");
    auto* comparison = get<gui::TrendChart>(window, "compareChart");
    const auto option = [](gui::TrendChart* chart, const QString& text) {
        for (auto* button : chart->parentWidget()->findChildren<QPushButton*>())
            if (button->text() == text) return button;
        throw std::runtime_error("missing chart option: " + text.toStdString());
    };
    const auto synced = [&](const QString& span, const QString& metric) {
        const auto legend = span + " · " + metric;
        for (auto* chart : {overview, comparison}) {
            if (!option(chart, span)->isChecked() || !option(chart, metric)->isChecked() ||
                !chart->accessibleDescription().contains(legend)) return false;
        }
        return get<QLabel>(window, "kpi1")->toolTip().contains(span);
    };
    click(window, "nav0");
    accessible_toggle(option(overview, "15 分钟"));
    accessible_toggle(option(overview, "p95"));
    check(synced("15 分钟", "p95"), "accessible overview choices update both charts and the KPI window");
    click(window, "nav1");
    accessible_toggle(option(comparison, "5 分钟"));
    accessible_toggle(option(comparison, "p50"));
    check(synced("5 分钟", "p50"), "accessible comparison choices propagate back to the overview");
    click(window, "nav0");
    reduction->setChecked(false);
}

void check_empty_comparison(gui::MainWindow& window) {
    auto* reduction = get<QCheckBox>(window, "reduceMotion");
    reduction->setChecked(true);
    click(window, "nav1");
    auto* groups = get<QScrollArea>(window, "groups");
    for (const QSize size : {QSize(920, 600), QSize(1440, 900)}) {
        window.resize(size);
        settle();
        const auto labels = groups->widget()->findChildren<QLabel*>();
        const bool fits = std::any_of(labels.begin(), labels.end(), [](const QLabel* label) {
            if (label->text() != "在总览中选择多条路径，或扩大统计时间范围。") return false;
            const auto area = label->contentsRect();
            const auto metrics = label->fontMetrics();
            return label->isVisible() && area.width() >= metrics.horizontalAdvance(label->text()) &&
                   area.height() >= metrics.height() && label->alignment().testFlag(Qt::AlignHCenter);
        });
        check(fits, "empty comparison centers the full hint within its available row");
    }
    click(window, "nav0");
    reduction->setChecked(false);
}

void check_fold_start() {
    QWidget host;
    host.resize(800, 160);
    QWidget page(&host);
    page.setGeometry(host.rect());
    page.setAutoFillBackground(true);
    gui::TransitionLayer layer(&host);
    host.show();
    settle();
    for (const bool forward : {true, false}) {
        auto colors = page.palette();
        colors.setColor(QPalette::Window, Qt::red);
        page.setPalette(colors);
        layer.play(gui::TransitionLayer::Effect::Fold, &page, forward);
        colors.setColor(QPalette::Window, Qt::blue);
        page.setPalette(colors);
        // Simulate synchronous page preparation. No animation tick can run before this paint.
        std::this_thread::sleep_for(24ms);
        const auto frame = host.grab().toImage();
        const int inset = frame.width() / 32;
        const int x = forward ? frame.width() - inset : inset;
        check(layer.isVisible() && frame.pixelColor(x, frame.height() / 2) == Qt::blue,
              forward ? "forward fold advances before the first timer tick"
                      : "reverse fold advances before the first timer tick");
        layer.finish();
    }
}

void check_layout(gui::MainWindow& window) {
    auto* pages = get<QStackedWidget>(window, "pages");
    auto* reduction = get<QCheckBox>(window, "reduceMotion");
    auto* layer = get<QWidget>(window, "transition");
    click(window, "nav1");
    check(layer->isVisible() && layer->testAttribute(Qt::WA_TransparentForMouseEvents), "fold uses an input-transparent layer");
    click(window, "nav2");
    window.resize(1280, 720);
    settle();
    check(layer->isHidden() && pages->currentIndex() == 2, "resize interrupts fold without switching back");
    click(window, "nav4");
    reduction->setChecked(true);
    check(layer->isHidden(), "reducing motion stops the in-flight transition");
    bool layout_ok = true;
    for (const QSize size : {QSize(920, 600), QSize(1024, 680), QSize(1210, 700), QSize(1280, 720),
                             QSize(1440, 900), QSize(1920, 1080), QSize(1024, 680), QSize(1440, 900)}) {
        window.resize(size);
        for (int i = 0; i < 5; ++i) {
            const auto id = QStringLiteral("nav%1").arg(i);
            click(window, id);
            settle();
            const auto* button = get<QPushButton>(window, id);
            const bool wide = size.width() >= 1210;
            const auto* run = get<QPushButton>(window, "run");
            const auto* body = pages->currentWidget();
            bool ok = window.size() == size && pages->currentIndex() == i && button->isChecked() &&
                      button->height() >= 44 && layer->isHidden() &&
                      window.rect().contains(run->mapTo(&window, run->rect().bottomRight()));
            for (auto* area : window.findChildren<QScrollArea*>()) {
                if (area->isVisible() && area->horizontalScrollBar()->maximum() != 0) {
                    ok = false;
                    std::cerr << "overflow " << area->objectName().toStdString() << "="
                              << area->horizontalScrollBar()->maximum() << '\n';
                }
            }
            if (i == 0) {
                ok = ok && get<QTableWidget>(window, "resultsTable")->isVisibleTo(body) &&
                     get<QWidget>(window, "wideResults")->isVisible() == wide &&
                     get<QWidget>(window, "compactResults")->isVisible() != wide;
            }
            if (!ok) std::cerr << "layout " << size.width() << 'x' << size.height() << " page " << i
                               << " actual " << window.width() << 'x' << window.height()
                               << " nav height " << button->height() << '\n';
            layout_ok = layout_ok && ok;
        }
    }
    check(layout_ok, "five pages fit six logical sizes, including repeated compact/wide reparenting");
    bool exclusive = true;
    const auto observe_theme = [&](const QString& name, const QString& other) {
        auto* first = get<QPushButton>(window, name);
        auto* second = get<QPushButton>(window, other);
        return QObject::connect(first, &QPushButton::toggled, &window, [second, &exclusive](bool on) {
            if (on && second->isChecked()) exclusive = false;
        });
    };
    const auto preview_change = observe_theme("previewDark", "previewLight");
    const auto sidebar_change = observe_theme("darkTheme", "lightTheme");
    click(window, "previewDark");
    settle();
    check(layer->isHidden() && get<QPushButton>(window, "darkTheme")->isChecked() &&
          get<QPushButton>(window, "nav4")->height() >= 44, "reduced-motion theme is immediate and navigation keeps its size");
    auto* check_public = get<QCheckBox>(window, "public");
    auto* settings_public = get<QCheckBox>(window, "settingsPublic");
    check(!check_public->isChecked() && !settings_public->isChecked(), "public targets are off by default");
    settings_public->click();
    const bool linked = check_public->isChecked();
    check_public->click();
    check(linked && !settings_public->isChecked() && !check_public->isChecked(), "scope switches stay synchronized");
    click(window, "nav0");
    click(window, "advanced");
    check(get<QLineEdit>(window, "httpEndpoint")->isVisible() && check_public->isVisible(),
          "advanced controls expose both proxy entry and scope");
    click(window, "advanced");
    click(window, "http");
    check(get<QLineEdit>(window, "httpEndpoint")->isVisible() && !get<QLineEdit>(window, "socksEndpoint")->isVisible(),
          "selecting a proxy reveals only its address");
    click(window, "http");
    click(window, "lightTheme");
    reduction->setChecked(false);
    click(window, "darkTheme");
    check(layer->isVisible(), "mirror is visible while motion is enabled");
    QObject::disconnect(preview_change);
    QObject::disconnect(sidebar_change);
    check(exclusive, "sidebar and theme previews never mark two themes during a switch");
    click(window, "lightTheme");
    click(window, "nav1");
    click(window, "nav0");
    settle(500);
    check(layer->isHidden() && pages->currentIndex() == 0 && get<QPushButton>(window, "lightTheme")->isChecked(),
          "rapid theme and page changes leave exactly the requested state");
}

void check_session_and_history(gui::MainWindow& window, const QDir& data) {
    const auto history = data.filePath("history.jsonl");
    const auto bytes = QFileInfo(history).size();
    auto* results = get<QTableWidget>(window, "resultsTable");
    auto* groups = window.findChild<QPushButton*>("openComparison");
    const bool available = groups && groups->isVisible() &&
                           get<QLabel>(window, "kpi1")->text() == "未知" && !get<QLabel>(window, "kpi1")->isVisible();
    if (available) {
        groups->click();
        check(get<QStackedWidget>(window, "pages")->currentIndex() == 1 &&
              get<QComboBox>(window, "compareTarget")->currentText() == "127.0.0.1:8081",
              "comparison link retains the chosen target");
        click(window, "nav0");
    }
    check(available, "separate identities use one comparison prompt without mixing latency");
    click(window, "clearResults");
    check(results->rowCount() == 0 && bytes > 0 && bytes == QFileInfo(history).size() &&
          get<QWidget>(window, "transition")->isVisible(), "dissolve clears only the live session");
    settle(510);
    check(!results->horizontalHeader()->isVisible() && get<QLabel>(window, "kpi1")->isVisible(),
          "empty overview has no clipped table headings and restores the metric slots");
    click(window, "nav3");
    auto* table = get<QTableWidget>(window, "historyTable");
    auto* query = get<QLineEdit>(window, "historySearch");
    query->setText("8081");
    auto* count = get<QLabel>(window, "historyCount");
    // Cached rows may already have the right count before the new read returns.
    if (!wait_for([&] { return table->rowCount() == 8 && count->text() == "匹配 4 条"; }))
        throw std::runtime_error("history refresh did not finish");
    int matches = 0;
    for (int i = 0; i < table->rowCount(); ++i) if (!table->isRowHidden(i)) ++matches;
    check(matches == 4 && table->rowCount() == 8, "search filters local rows without deleting any");
    auto* save = get<QPushButton>(window, "export");
    query->setText("no-matches");
    check(save->isEnabled() && save->text() == "导出历史" && save->menu()->actions().size() == 2 &&
          get<QLabel>(window, "historyCount")->text() == "匹配 0 条",
          "empty search keeps both history export formats available");
    query->clear();
    click(window, "nav4");
    bool seen = false;
    QTimer::singleShot(0, &window, [&window, &seen] {
        auto* confirmation = window.findChild<QDialog*>("confirmHistory");
        if (confirmation) {
            seen = get<QPushButton>(*confirmation, "dismiss")->isDefault();
            confirmation->reject();
        }
    });
    click(window, "clearHistory");
    check(seen && QFileInfo(history).size() == bytes, "cancel is the safe default for permanent history removal");
    click(window, "nav0");
    settle(300);
}

void check_probes(gui::MainWindow& window, const QDir& data) {
    auto* target = get<QLineEdit>(window, "target");
    auto* url = get<QLineEdit>(window, "url");
    auto* run = get<QPushButton>(window, "run");
    auto* results = get<QTableWidget>(window, "resultsTable");
    auto* head = get<QLabel>(window, "statusHeading");
    auto* island = get<QWidget>(window, "activityIsland");
    auto* advanced = get<QPushButton>(window, "advanced");
    if (!advanced->isChecked()) advanced->click();
    target->setText("example.invalid:443");
    run->click();
    settle();
    auto* denied = window.findChild<QDialog*>("warning");
    check(denied && denied->isVisible() && target->isEnabled() && results->rowCount() == 0,
          "invalid public scope opens a warning without starting a job");
    if (denied) denied->reject();
    settle();
    mock::HttpMock server(0, 200, 25);
    mock::TcpBlackholeMock slow;
    if (!server.port() || !slow.port()) throw std::runtime_error("loopback fixture unavailable");
    const auto address = QStringLiteral("127.0.0.1:%1").arg(server.port());
    target->setText(address);
    url->setText("http://" + address + "/health");
    get<QSpinBox>(window, "icmp")->setValue(1);
    for (int i = 0; i < 3; ++i) {
        run->click();
        if (!wait_for([&] { return target->isEnabled(); })) throw std::runtime_error("loopback run did not settle");
    }
    check(results->rowCount() == 3 && results->item(2, 6)->text() == "200" && head->text() == "链路可达" &&
          get<QLabel>(window, "kpi0")->text() == "100.0%" && get<QLabel>(window, "kpi1")->text().endsWith(" ms"),
          "three loopback HTTP 200 runs update status, table and percentiles");
    const auto success = get<QLabel>(window, "statusSummary")->text();
    check(success.contains("成功 1") && success.contains("失败 0"), "refresh preserves per-run counts");
    const auto before = QFileInfo(data.filePath("history.jsonl")).size();
    get<QCheckBox>(window, "recordHistory")->setChecked(false);
    const auto endpoint = QStringLiteral("127.0.0.1:%1").arg(slow.port());
    target->setText(endpoint);
    url->setText("http://" + endpoint + "/");
    run->click();
    settle(170);
    check(!target->isEnabled() && !get<QCheckBox>(window, "settingsPublic")->isEnabled() &&
          !get<QPushButton>(window, "clearHistory")->isEnabled() && !get<QPushButton>(window, "clearResults")->isEnabled()
          && island->accessibleDescription().contains("0 / 1"), "busy island shows current job total and locks configuration");
    click(window, "nav1");
    click(window, "darkTheme");
    run->click();
    if (!wait_for([&] { return target->isEnabled(); })) throw std::runtime_error("cancellation did not settle");
    check(head->text() == "诊断已取消" && island->accessibleDescription().contains("取消") &&
          results->rowCount() >= 3 && QFileInfo(data.filePath("history.jsonl")).size() == before,
          "cancel from another page retains results and respects disabled history");
    click(window, "nav0");
    click(window, "lightTheme");
    settle(490);
    check(run->isEnabled() && get<QCheckBox>(window, "recordHistory")->isEnabled(),
          "configuration and actions restored after cancellation");
}

void check_boundaries(gui::MainWindow& window) {
    get<QCheckBox>(window, "reduceMotion")->setChecked(true);
    click(window, "clearResults");
    auto* chart = get<gui::TrendChart>(window, "overviewChart");
    core::ProbeResult failed;
    failed.target_id = failed.target_label = "127.0.0.1:8888";
    failed.actual_path = "direct";
    failed.timestamp = core::Clock::now();
    failed.error = core::make_error(core::ErrorCode::Timeout, "tcp", "fixture timeout", 10060);
    inject(window, failed);
    settle(70);
    check(chart->accessibleDescription().contains("失败") &&
          get<QTableWidget>(window, "resultsTable")->item(0, 8)->text().contains("10060"),
          "all-failed series explains failure and preserves the error code");
    click(window, "clearResults");
    failed.error = core::make_error(core::ErrorCode::Cancelled, "run", "cancelled");
    inject(window, failed);
    settle(70);
    check(chart->accessibleDescription().contains("取消"), "cancellation has a distinct empty state");
    click(window, "clearResults");
    const std::string long_target = "[2001:db8:abcd:1234:5678:abcd:1234:5678]:65535";
    sample(window, long_target, 59999.9, 12);
    sample(window, long_target, 59999.9, 6);
    settle(70);
    auto* p95 = get<QLabel>(window, "kpi2");
    check(p95->text() == "未知" && chart->accessibleDescription().contains("3"),
          "insufficient samples never fabricate a percentile");
    sample(window, long_target, 59999.9, 1);
    settle(70);
    bool fits = p95->text() == "59999.9 ms";
    for (int width : {920, 1210, 1440}) {
        window.resize(width, 680);
        settle();
        const int actual = p95->fontMetrics().horizontalAdvance(p95->text());
        const int available = p95->contentsRect().width();
        if (actual > available) std::cerr << "KPI at " << width << ": " << actual << " > " << available << '\n';
        fits = fits && actual <= available;
    }
    check(fits && get<QComboBox>(window, "overviewTarget")->toolTip() == QString::fromStdString(long_target),
          "long target is available in full and five-digit latency fits narrow and wide layouts");
    QEvent leave(QEvent::Leave);
    QApplication::sendEvent(chart, &leave);
    const auto plain = chart->grab().toImage();
    const QPointF point = chart->rect().center();
    QMouseEvent move(QEvent::MouseMove, point, point, Qt::NoButton, Qt::NoButton, Qt::NoModifier);
    QApplication::sendEvent(chart, &move);
    const auto hovered = chart->grab().toImage();
    QApplication::sendEvent(chart, &leave);
    check(hovered != plain && chart->grab().toImage() == plain,
          "hover highlights a recorded point and restores the plot on leave");
}

void check_background_history(const QDir& data) {
    const auto path = data.filePath("many");
    set_fixture_directory(path);
    storage::HistoryStore store(path.toStdWString());
    std::vector<core::ProbeResult> records(462);
    int i = 0;
    for (auto& r : records) {
        r.target_id = r.target_label = "record-" + std::to_string(++i);
        r.host = "127.0.0.1";
        r.port = 80;
        r.actual_path = "direct";
        r.success = true;
    }
    records.front().timestamp -= 24h * 400;
    if (!store.append_batch(records).ok()) throw std::runtime_error("large history fixture");
    {
        QFile file(path + "/history.jsonl");
        if (!file.open(QIODevice::Append) || file.write("{broken\n") != 8) throw std::runtime_error("broken line");
    }
    {
        gui::MainWindow window;
        get<QCheckBox>(window, "reduceMotion")->setChecked(true);
        window.show();
        auto* table = get<QTableWidget>(window, "historyTable");
        auto* count = get<QLabel>(window, "historyCount");
        auto* save = get<QPushButton>(window, "export");
        click(window, "nav3");
        check(count->text().contains("读取") && table->rowCount() == 0 && !save->isEnabled() &&
              table->accessibleDescription().contains("读取"),
              "history navigation yields to the event loop before binding rows");
        click(window, "reloadHistory");
        click(window, "nav0");
        sample(window, "newest", 10, 0);
        click(window, "nav3");
        click(window, "reloadHistory");
        auto* search = get<QLineEdit>(window, "historySearch");
        search->setText("newest");
        check(wait_for([&] { return table->rowCount() == 300 && save->isEnabled() &&
                                    table->item(0, 1)->text() == "newest"; }) &&
              count->text() == "匹配 1 条" && !table->isRowHidden(0) && table->isRowHidden(1),
              "latest refresh wins after navigation, pending append and search");
        search->clear();
        check(count->text() == "462 条" && count->toolTip().contains("跳过 1") &&
              table->rowCount() == 300 && table->item(299, 1)->text() == "record-164",
              "history count excludes expired and corrupt rows while retaining the newest 300");
        const auto dest = path + "/all.json";
        const bool queued = QMetaObject::invokeMethod(&window, "write_export", Qt::DirectConnection,
                                                       Q_ARG(bool, true), Q_ARG(bool, true), Q_ARG(QString, dest));
        check(queued && !save->isEnabled() && wait_for([&] { return save->isEnabled(); }),
              "history export returns to the UI while the file worker finishes");
        QFile file(dest);
        const auto report = file.open(QIODevice::ReadOnly)
            ? storage::Json::parse(file.readAll().toStdString()) : std::nullopt;
        check(report && report->as_object().at("count").as_number() == 462.0 &&
              report->as_object().at("results").as_array().size() == 462u,
              "full history export includes valid off-screen rows");
        const auto source = path + "/HISTORY.jsonl";
        const auto bytes = QFileInfo(source).size();
        const bool attempted = QMetaObject::invokeMethod(&window, "write_export", Qt::DirectConnection,
                                                         Q_ARG(bool, true), Q_ARG(bool, false), Q_ARG(QString, source));
        check(attempted && wait_for([&] { return window.findChild<QDialog*>("warning") != nullptr; }) &&
              bytes > 0 && bytes == QFileInfo(source).size(), "GUI rejects exporting over the history file");
        for (auto* dialog : window.findChildren<QDialog*>("warning")) dialog->reject();
        click(window, "nav0");
        for (int n = 0; n < 12; ++n) sample(window, "final", 11, 0);
    }
    const auto complete = store.load_checked(24h * 365);
    check(complete.ok() && complete->total == 474 && complete->results.back().target_id == "final",
          "window destruction drains pending history writes");
}

void confirm_fixture_clear(gui::MainWindow& window) {
    click(window, "nav4");
    QTimer::singleShot(0, &window, [&window] {
        if (auto* box = window.findChild<QDialog*>("confirmHistory")) box->accept();
    });
    click(window, "clearHistory");
}

void check_clear_order(const QDir& data) {
    const auto path = data.filePath("clear-fixture");
    set_fixture_directory(path);
    storage::HistoryStore store(path.toStdWString());
    gui::MainWindow window;
    get<QCheckBox>(window, "reduceMotion")->setChecked(true);
    window.show();
    for (int i = 0; i < 6; ++i) sample(window, "before-clear", 12, 0);
    click(window, "nav3");
    confirm_fixture_clear(window);
    auto* button = get<QPushButton>(window, "clearHistory");
    check(wait_for([&] { return button->isEnabled(); }) && !std::filesystem::exists(store.file()) &&
          get<QTableWidget>(window, "resultsTable")->rowCount() == 6,
          "confirmed fixture clear follows earlier writes and keeps the live session");
    sample(window, "after-clear", 20, 0);
    click(window, "nav3");
    auto* table = get<QTableWidget>(window, "historyTable");
    check(wait_for([&] { return table->rowCount() == 1 && table->item(0, 1)->text() == "after-clear"; }) &&
          store.load().size() == 1, "later writes cannot be lost to an older queued clear");
}

void check_close_during_run(const QDir& data) {
    const auto path = data.filePath("closing");
    set_fixture_directory(path);
    mock::TcpBlackholeMock slow;
    gui::MainWindow window;
    get<QCheckBox>(window, "reduceMotion")->setChecked(true);
    window.show();
    auto* snapshot = get<QScrollArea>(window, "snapshotDetail");
    check(wait_for([&] { return snapshot->widget() != nullptr; }), "initial snapshot is bound after startup");
    QPointer<QWidget> previous(snapshot->widget());
    click(window, "refreshSnapshot");
    click(window, "refreshSnapshot");
    check(previous && wait_for([&] { return previous.isNull() && snapshot->widget(); }),
          "snapshot refresh yields and coalesces duplicate clicks");
    const auto address = QStringLiteral("127.0.0.1:%1").arg(slow.port());
    QStringList repeated;
    for (int i = 0; i < 9; ++i) repeated << address;
    get<QLineEdit>(window, "target")->setText(repeated.join(","));
    get<QLineEdit>(window, "url")->clear();
    get<QSpinBox>(window, "icmp")->setValue(1);
    click(window, "run");
    window.close();
    check(wait_for([&] { return !window.isVisible(); }) &&
          get<QTableWidget>(window, "resultsTable")->rowCount() == 9,
          "closing an active window delivers every duplicate job before exit");
    const auto saved = storage::HistoryStore(path.toStdWString()).load();
    check(saved.size() == 9 && std::all_of(saved.begin(), saved.end(), [](const auto& row) {
        return row.error.code == core::ErrorCode::Cancelled;
    }), "cancelled results are written once per job on close");
}

void check_history_error(const QDir& data) {
    const auto sub = data.filePath("unwritable");
    if (!data.mkpath("unwritable/history.jsonl")) throw std::runtime_error("history failure fixture");
    set_fixture_directory(sub);
    gui::MainWindow window;
    get<QCheckBox>(window, "reduceMotion")->setChecked(true);
    window.show();
    sample(window, "127.0.0.1:8081", 10, 1);
    sample(window, "127.0.0.1:8081", 11, 0);
    settle(70);
    const auto notices = window.findChildren<QDialog*>("warning");
    check(!notices.isEmpty() && !gui::motion_enabled(get<QPushButton>(*notices.first(), "dismiss")),
          "the warning dialog inherits reduced motion");
    check(notices.size() == 1 && notices.first()->isVisible() &&
          get<QLabel>(window, "historyWarning")->text().contains("2 次") &&
          get<QTableWidget>(window, "resultsTable")->rowCount() == 2 && get<QPushButton>(window, "export")->isEnabled(),
          "write failure warns once, counts retries and keeps results exportable");
    for (auto* notice : notices) notice->reject();
    click(window, "nav3");
    check(wait_for([&] { return get<QLabel>(window, "historyCount")->text().contains("读取失败"); }, 1200) &&
          !get<QPushButton>(window, "export")->isEnabled() &&
          get<QTableWidget>(window, "historyTable")->accessibleDescription().contains("失败"),
          "history read failure is distinct from an empty history");
    confirm_fixture_clear(window);
    check(wait_for([&] { return get<QPushButton>(window, "clearHistory")->isEnabled(); }) &&
          QFileInfo(sub + "/history.jsonl").isDir(), "clear refuses a directory in place of a history file");
    for (auto* dialog : window.findChildren<QDialog*>("warning")) dialog->reject();
}

} // namespace

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    qputenv("QT_QPA_FONTDIR", qgetenv("WINDIR") + "/Fonts");
    QApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
    QApplication app(argc, argv);
    QFont ui_font(QStringLiteral("Microsoft YaHei UI"), 9);
    ui_font.setHintingPreference(QFont::PreferFullHinting);
    app.setFont(ui_font);
    if (!QFontMetrics(ui_font).inFont(QChar(0x4e2d))) {
        std::cerr << "Offscreen CJK font unavailable" << std::endl;
        return 2;
    }
    QTemporaryDir data(QDir::current().absoluteFilePath("gui-test-XXXXXX"));
    if (!data.isValid()) return 2;
    set_fixture_directory(data.path());
    try {
        gui::MainWindow window;
        window.resize(1440, 900);
        if (argc == 3 && QString::fromLocal8Bit(argv[1]) == "--render") {
            render(window, QDir(QString::fromLocal8Bit(argv[2])));
            return 0;
        }
        get<QCheckBox>(window, "reduceMotion")->setChecked(false);
        window.show();
        const auto* intro = get<QWidget>(window, "transition");
        check(intro->isVisible(), "startup begins directly on the overview with an animated mark");
        QKeyEvent skip(QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier);
        QApplication::sendEvent(&window, &skip);
        check(intro->isHidden(), "Escape skips the startup animation");
        settle(800);
        check_empty_comparison(window);
        check_accessible_selections(window);
        check_fold_start();
        const int initial_height = get<QFrame>(window, "runSummary")->height();
        regressions(window);
        check(std::abs(initial_height - get<QFrame>(window, "runSummary")->height()) <= 3,
              "summary height stays stable when samples arrive");
        check_layout(window);
        check_session_and_history(window, QDir(data.path()));
        check_probes(window, QDir(data.path()));
        check_boundaries(window);
        window.hide();
        check_background_history(QDir(data.path()));
        check_clear_order(QDir(data.path()));
        check_close_during_run(QDir(data.path()));
        check_history_error(QDir(data.path()));
    } catch (const std::exception& error) {
        std::cerr << error.what() << std::endl;
        return 2;
    }
    return failures == 0 ? 0 : 1;
}
