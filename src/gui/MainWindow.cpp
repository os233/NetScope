#include "MainWindow.hpp"
#include "Motion.hpp"
#include "Widgets.hpp"
#include "Exporter.hpp"
#include "HistoryStore.hpp"
#include "Json.hpp"
#include "ProbeBackendWin32.hpp"
#include "SnapshotCards.hpp"
#include "Statistics.hpp"
#include "Theme.hpp"
#include "Validation.hpp"

#include <QApplication>
#include <QButtonGroup>
#include <QClipboard>
#include <QCloseEvent>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QScreen>
#include <QScrollBar>
#include <QTimer>
#include <algorithm>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyleFactory>
#include <QTimeZone>
#include <QTabWidget>
#include <QVBoxLayout>

namespace netscope::gui {
namespace {

using namespace std::chrono_literals;

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString hms(core::TimePoint tp) {
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>(tp.time_since_epoch()).count();
    return QDateTime::fromSecsSinceEpoch(static_cast<qint64>(sec), QTimeZone::systemTimeZone())
        .toString(QStringLiteral("HH:mm:ss"));
}

QString hms_tenths(core::TimePoint tp) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(tp.time_since_epoch()).count();
    QString s = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(ms), QTimeZone::systemTimeZone())
        .toString(QStringLiteral("HH:mm:ss.zzz"));
    s.chop(2);
    return s;
}

QString opt_ms(const std::optional<double>& v, int decimals = 1) {
    if (v && *v >= 0.0 && *v < 0.1) return QStringLiteral("<0.1 ms");
    return v ? QString::number(*v, 'f', decimals) + QStringLiteral(" ms") : QStringLiteral("未知");
}

QString opt_pct(const std::optional<double>& v) {
    return v ? QString::number(*v * 100.0, 'f', 1) + QStringLiteral("%") : QStringLiteral("未知");
}

QString range_label(int sec) {
    if (sec < 60) return QString::number(sec) + QStringLiteral(" 秒");
    return QString::number(sec / 60) + QStringLiteral(" 分钟");
}

QDateTime local_time(core::TimePoint tp) {
    const auto ms = std::chrono::duration_cast<core::Milliseconds>(tp.time_since_epoch()).count();
    return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::systemTimeZone());
}

QString outcome(const core::ProbeResult& r) {
    if (r.success) return QStringLiteral("成功");
    if (r.error.code == core::ErrorCode::Cancelled) return QStringLiteral("已取消");
    return QStringLiteral("%1 (%2)").arg(qs(error_code_name(r.error.code))).arg(r.error.raw_code);
}

QString outcome_role(const core::ProbeResult& r) {
    if (r.success) return QStringLiteral("ok");
    return r.error.code == core::ErrorCode::Cancelled ? QStringLiteral("cancel") : QStringLiteral("err");
}

void caption(QLabel* target, const QString& text) {
    target->setText(text);
    target->setToolTip(text.toHtmlEscaped());
}

// Mirror application state without re-entering the group handler. Keep button notifications active.
void sync_selection(QAbstractButton* button) {
    const QSignalBlocker blocker(button->group());
    button->setChecked(true);
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent),
    history_store_(std::make_unique<storage::HistoryStore>(storage::default_data_dir())) {
    setWindowTitle(QStringLiteral("NetScope  ·  只读网络诊断"));
    setWindowIcon(symbol(Glyph::Brand));
    setProperty("reduceMotion", system_motion_reduced());
    setMinimumSize(920, 600);
    const auto available = screen()->availableGeometry().size();
    resize(qBound(920, available.width() - 72, 1510), qBound(600, available.height() - 88, 940));
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    build_ui();
    apply_theme(false);
    compact_ = width() >= 1210;
    update_compact_layout();
    select_view(0);
    set_status_text(QStringLiteral("等待诊断"), QStringLiteral("选择目标和路径，开始诊断"),
                    QStringLiteral("只读探测，不改变网络设置"), QStringLiteral("已就绪"), "pillInfo");
    refresh_overview();
    refresh_snapshot();
    refresh_timer_ = new QTimer(this);
    refresh_timer_->setSingleShot(true);
    refresh_timer_->setInterval(32);
    connect(refresh_timer_, &QTimer::timeout, this, &MainWindow::refresh_overview);
    connect(this, &MainWindow::result_ready, this, &MainWindow::on_result_ready, Qt::QueuedConnection);
    connect(this, &MainWindow::probe_finished, this, &MainWindow::on_finished, Qt::QueuedConnection);
}

MainWindow::~MainWindow() {
    history_request_.cancel();
    snapshot_request_.cancel();
    if (token_) token_->cancel();
    if (worker_.joinable()) worker_.join();
    local_tasks_.drain();
}

void MainWindow::showEvent(QShowEvent* event) {
    QMainWindow::showEvent(event);
    if (first_show_) {
        first_show_ = false;
        transition_->play(TransitionLayer::Effect::Intro, central_);
    }
}

void MainWindow::closeEvent(QCloseEvent* event) {
    transition_->finish();
    history_request_.cancel();
    if (running_) {
        // Keep the event loop alive for queued results before closing the last window.
        close_pending_ = true;
        if (!finish_pending_) cancel_probe_if_running();
        primary_btn_->setEnabled(false);
        event->ignore();
        return;
    }
    QMainWindow::closeEvent(event);
}

void MainWindow::apply_theme(bool dark) {
    dark_theme_ = dark;
    qApp->setPalette(netscope::gui::palette(dark));
    // Hidden pages pick up this sheet on entry instead of repolishing the whole application.
    const auto sheet = stylesheet(dark);
    side_->setStyleSheet(sheet);
    header_->setStyleSheet(sheet);
    pages_->currentWidget()->setStyleSheet(sheet);
    overview_chart_->set_theme(dark);
    compare_chart_->set_theme(dark);
    sync_selection(dark ? dark_btn_ : light_btn_);
    sync_selection(theme_previews_[dark ? 1 : 0]);
}

void MainWindow::set_dark_theme(bool dark) {
    if (dark_theme_ == dark) return;
    transition_->play(TransitionLayer::Effect::Mirror, central_, dark);
    apply_theme(dark);
}

void MainWindow::select_view(int index) {
    if (index < 0 || index >= pages_->count()) return;
    const int old = pages_->currentIndex();
    if (old == 3 && index != 3) {
        history_request_.cancel();
        history_loading_ = false;
    }
    if (index != old) transition_->play(TransitionLayer::Effect::Fold, pages_, index > old);
    if (pages_->widget(index)->styleSheet() != header_->styleSheet())
        pages_->widget(index)->setStyleSheet(header_->styleSheet());
    pages_->setCurrentIndex(index);
    sync_selection(nav_buttons_[index]);
    const QStringList titles{"实时总览", "路径对比", "系统快照", "历史记录", "设置与隐私"};
    const QStringList descriptions{
        "查看本次会话的连通性和延迟表现",
        "比较同一目标在不同路径下的成功率与延迟",
        "只读查看网卡、DNS、默认路由和系统代理",
        "查看并导出保存在本机的诊断结果",
        "配置外观、探测范围与本地存储"
    };
    page_title_->setText(titles[index]);
    caption(page_sub_, descriptions[index]);
    if (index == 1) refresh_group_cards();
    if (index == 3) refresh_history();
    update_actions();
}

void MainWindow::set_window_seconds(int seconds) {
    window_seconds_ = seconds;
    for (auto* group : window_groups_) sync_selection(group->button(seconds));
    refresh_overview();
}

void MainWindow::set_show_p95(bool p95) {
    show_p95_ = p95;
    for (auto* group : metric_groups_) sync_selection(group->button(p95 ? 1 : 0));
    refresh_charts();
}

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    update_compact_layout();
}

void MainWindow::update_compact_layout() {
    const bool small = width() < 1210;
    if (small == compact_) return;
    compact_ = small;
    side_->setFixedWidth(small ? 82 : 204);
    side_->layout()->setContentsMargins(small ? 8 : 13, 21, small ? 8 : 13, 16);
    header_->setFixedHeight(small ? 75 : 88);
    island_->setFixedWidth(small ? 184 : 224);
    const QStringList brief{"总览", "对比", "快照", "历史", "设置"};
    for (int i = 0; i < 5; ++i) {
        nav_buttons_[i]->setText(small ? brief[i] : nav_buttons_[i]->accessibleName());
        set_style_property(nav_buttons_[i], "compact", small);
    }
    for (auto* lb : side_->findChildren<QLabel*>()) lb->setVisible(!small);
    side_->findChild<QWidget*>("localNotice")->setVisible(!small);
    theme_row_->setDirection(small ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    for (auto* b : {light_btn_, dark_btn_}) b->setText(small ? QString() : b->accessibleName());
    status_card_->setMinimumWidth(small ? 197 : 245);
    status_card_->setMaximumWidth(small ? 225 : 350);
    for (int i = 0; i < 5; ++i) {
        set_style_property(kpi_values_[i], "compact", small);
    }
    for (auto* plot : {overview_chart_, compare_chart_}) {
        plot->set_compact(small);
        plot->setMinimumHeight(small ? 150 : 178);
    }
    if (small) {
        bottom_tabs_->addTab(results_panel_, QStringLiteral("详细结果"));
        bottom_tabs_->addTab(snapshot_panel_, QStringLiteral("系统快照"));
        bottom_tabs_->setCurrentIndex(0);
    } else if (bottom_tabs_->count() != 0) {
        bottom_tabs_->clear();
        bottom_wide_->addWidget(results_panel_);
        bottom_wide_->addWidget(snapshot_panel_);
        results_panel_->show();
        snapshot_panel_->show();
        bottom_wide_->setSizes({840, 360});
    }
    bottom_tabs_->setVisible(small);
    bottom_wide_->setVisible(!small);
}

void MainWindow::update_actions() {
    const int view = pages_->currentIndex();
    const bool history = view == 3;
    export_btn_->setVisible(view == 0 || view == 1 || history);
    export_btn_->setText(history ? QStringLiteral("导出历史") : QStringLiteral("导出会话"));
    const bool can_export = history ? history_total_ && !history_loading_ && !history_clearing_
                                    : !session_.results().empty();
    export_btn_->setEnabled(can_export && !exporting_);
    export_btn_->setToolTip(history ? QStringLiteral("导出近 365 天的所有本地记录") : QStringLiteral("导出当前会话结果为 CSV 或 JSON"));
    clear_results_btn_->setEnabled(!running_ && !session_.results().empty());
    clear_history_btn_->setEnabled(!running_ && !history_clearing_ && !exporting_);
    result_count_->setText(QStringLiteral("%1 条").arg(session_.results().size()));
}

bool MainWindow::build_jobs(std::vector<core::ProbeJob>& jobs,
                            core::ProbeConfig& cfg,
                            QString& error) {
    const auto split = [](const QString& text, const QString& pattern) {
        return text.split(QRegularExpression(pattern), Qt::SkipEmptyParts);
    };
    const auto target_tokens = split(target_edit_->text(), QStringLiteral("[,;\\s]+"));
    if (target_tokens.isEmpty()) { error = QStringLiteral("请填写至少一个诊断目标（HOST[:PORT]）"); return false; }
    const auto url_tokens = url_edit_->text().trimmed().isEmpty()
        ? QStringList{} : split(url_edit_->text(), QStringLiteral("\\s+"));
    if (url_tokens.size() > 1 && target_tokens.size() != url_tokens.size()) {
        error = QStringLiteral("多目标时请留空 URL，或提供与目标数量一致的 URL");
        return false;
    }

    std::vector<core::ProbeTarget> targets;
    for (int i = 0; i < target_tokens.size(); ++i) {
        const std::string url = url_tokens.isEmpty() ? std::string()
            : (url_tokens.size() == 1 ? url_tokens[0] : url_tokens[i]).toStdString();
        auto parsed = core::parse_target_spec(target_tokens[i].toStdString(), url);
        if (!parsed.ok()) { error = qs(parsed.error().message); return false; }
        auto scope = core::validate_network_scope(parsed.value().host, parsed.value().port,
                                                  public_check_->isChecked(), "目标");
        if (!scope.ok()) { error = qs(scope.error().message); return false; }
        targets.push_back(std::move(parsed.value()));
    }

    const bool use_direct = direct_chip_->isChecked();
    const bool use_http = http_chip_->isChecked();
    const bool use_socks = socks_chip_->isChecked();
    if (!use_direct && !use_http && !use_socks) {
        error = QStringLiteral("请至少选择一条显式探测路径（直连 / HTTP 代理 / SOCKS5 代理）");
        return false;
    }
    core::ProxySpec http_spec, socks_spec;
    if (use_http) {
        auto parsed = core::parse_proxy_spec(http_proxy_edit_->text().toStdString(), core::ProbePathKind::HttpProxy);
        if (!parsed.ok()) { error = qs(parsed.error().message); return false; }
        auto scope = core::validate_network_scope(parsed.value().host, parsed.value().port,
                                                  public_check_->isChecked(), "HTTP 代理");
        if (!scope.ok()) { error = qs(scope.error().message); return false; }
        http_spec = std::move(parsed.value());
    }
    if (use_socks) {
        auto parsed = core::parse_proxy_spec(socks5_proxy_edit_->text().toStdString(), core::ProbePathKind::Socks5Proxy);
        if (!parsed.ok()) { error = qs(parsed.error().message); return false; }
        auto scope = core::validate_network_scope(parsed.value().host, parsed.value().port,
                                                  public_check_->isChecked(), "SOCKS5 代理");
        if (!scope.ok()) { error = qs(scope.error().message); return false; }
        socks_spec = std::move(parsed.value());
    }

    cfg.timeout_ms = timeout_spin_->value();
    cfg.samples = icmp_samples_spin_->value();
    cfg.max_concurrency = concurrency_spin_->value();
    cfg.allow_public_net = public_check_->isChecked();
    auto validated = core::validate_config(cfg);
    if (!validated.ok()) { error = qs(validated.error().message); return false; }

    jobs.clear();
    for (const auto& t : targets) {
        if (use_direct) jobs.push_back({t, std::nullopt});
        if (use_http) jobs.push_back({t, http_spec});
        if (use_socks) jobs.push_back({t, socks_spec});
    }
    return true;
}

void MainWindow::start_or_cancel() {
    if (running_) {
        cancel_probe_if_running();
        primary_btn_->setEnabled(false);
        primary_btn_->setText(QStringLiteral("取消中…"));
        set_status_text(QStringLiteral("正在取消"), QStringLiteral("等待在途探测结束"),
                        QStringLiteral("已完成的样本会保留"), QStringLiteral("取消中"), "pillWarn");
        return;
    }
    std::vector<core::ProbeJob> jobs;
    core::ProbeConfig cfg;
    QString error;
    if (!build_jobs(jobs, cfg, error)) {
        if (pages_->currentIndex() != 0) select_view(0);
        transition_->finish();
        warning(this, QStringLiteral("输入校验未通过"), error);
        return;
    }
    token_ = std::make_unique<core::CancellationToken>();
    running_ = true;
    run_ok_ = run_fail_ = 0;
    history_append_failures_ = 0;
    history_warn_->hide();
    run_progress_.start(static_cast<int>(jobs.size()));
    set_config_enabled(false);
    primary_btn_->setText(QStringLiteral("取消诊断"));
    primary_btn_->setIcon(symbol(Glyph::Stop, Ink::Primary));
    set_style_property(primary_btn_, "role", "stop");
    island_->set_progress(0, run_progress_.planned);
    set_status_text(QStringLiteral("正在诊断"), QStringLiteral("本轮共 %1 个任务").arg(jobs.size()),
                    QStringLiteral("随时可以取消"), QStringLiteral("探测中"), "pillInfo");
    refresh_charts();

    auto* raw_token = token_.get();
    worker_ = std::thread([this, jobs = std::move(jobs), cfg, raw_token]() {
        auto backend = platform::make_probe_backend_win32();
        core::Engine engine(*backend);
        engine.run(jobs, cfg, *raw_token, [this](const core::ProbeResult& r) {
            emit result_ready(QByteArray::fromStdString(storage::result_to_json(r).dump()));
        });
        emit probe_finished();
    });
}

void MainWindow::cancel_probe_if_running() {
    if (running_ && token_) token_->cancel();
}

void MainWindow::set_config_enabled(bool enabled) {
    for (auto* control : std::initializer_list<QWidget*>{
             target_edit_, url_edit_, http_proxy_edit_, socks5_proxy_edit_,
             timeout_spin_, icmp_samples_spin_, concurrency_spin_, public_check_,
             direct_chip_, http_chip_, socks_chip_, public_settings_check_, history_enabled_check_}) {
        control->setEnabled(enabled);
    }
    update_actions();
}

void MainWindow::on_result_ready(const QByteArray& json_line) {
    auto parsed = storage::Json::parse(json_line.toStdString());
    if (!parsed) return;
    auto decoded = storage::result_from_json(*parsed);
    if (!decoded.ok()) return;
    core::ProbeResult r = std::move(decoded.value());
    // All result signals precede probe_finished. Do not compare a millisecond
    // timestamp after serialization with a higher-precision start time.
    if (r.success) ++run_ok_;
    else if (r.error.code != core::ErrorCode::Cancelled) ++run_fail_;
    session_.append(std::move(r));
    if (history_enabled_) save_history(session_.results().back());
    append_row(session_.results().back());
    run_progress_.on_result();
    island_->set_progress(run_progress_.completed, run_progress_.planned);
    if (!refresh_timer_->isActive()) refresh_timer_->start();
}

void MainWindow::save_history(const core::ProbeResult& result) {
    ++pending_writes_;
    local_tasks_.submit([store = history_store_.get(), result] { return store->append(result); },
        [this](core::Result<void> rec) {
            --pending_writes_;
            if (!rec.ok()) {
                ++history_append_failures_;
                const QString msg = QStringLiteral("本地历史写入失败（%1 次）  %2。当前结果仍可导出为 CSV 或 JSON。")
                    .arg(history_append_failures_).arg(qs(rec.error().message));
                caption(history_warn_, msg);
                history_warn_->show();
                if (!history_warning_shown_ && !close_pending_) {
                    history_warning_shown_ = true;
                    warning(this, QStringLiteral("无法写入本地历史"), msg + QStringLiteral("\n请检查数据目录权限。"));
                }
            }
            if (finish_pending_ && pending_writes_ == 0) on_finished();
        });
}

void MainWindow::on_finished() {
    if (pending_writes_) {
        finish_pending_ = true;
        primary_btn_->setEnabled(false);
        primary_btn_->setText(QStringLiteral("保存中…"));
        return;
    }
    finish_pending_ = false;
    running_ = false;
    if (worker_.joinable()) worker_.join();
    if (close_pending_) {
        close_pending_ = false;
        close();
        return;
    }
    refresh_timer_->stop();
    set_config_enabled(true);
    primary_btn_->setEnabled(true);
    primary_btn_->setText(QStringLiteral("开始诊断"));
    primary_btn_->setIcon(symbol(Glyph::Play, Ink::Primary));
    set_style_property(primary_btn_, "role", "primary");
    const QString counts = QStringLiteral("本轮成功 %1  ·  失败 %2").arg(run_ok_).arg(run_fail_);
    if (token_ && token_->is_cancelled()) {
        set_status_text(QStringLiteral("诊断已取消"), counts, QStringLiteral("已保留完成的样本"), QStringLiteral("已取消"), "pillWarn");
    } else if (run_ok_ == 0) {
        set_status_text(QStringLiteral("诊断失败"), counts, QStringLiteral("请查看明细中的错误码"), QStringLiteral("失败"), "pillErr");
    } else if (run_fail_ > 0) {
        set_status_text(QStringLiteral("部分成功"), counts, QStringLiteral("失败样本不计入延迟"), QStringLiteral("部分成功"), "pillWarn");
    } else {
        set_status_text(QStringLiteral("链路可达"), counts, QStringLiteral("直连仍受系统路由与 TUN 影响"), QStringLiteral("完成"), "pillOk");
    }
    refresh_overview();
    if (pages_->currentIndex() == 3 && history_enabled_) refresh_history();
}

void MainWindow::append_row(const core::ProbeResult& r) {
    if (table_->rowCount() == static_cast<int>(SessionModel::kMaxResults)) table_->removeRow(0);
    const int row = table_->rowCount();
    table_->insertRow(row);
    auto cell = [&](int col, const QString& text, const QString& role = {}) {
        auto* item = new QTableWidgetItem(text);
        item->setToolTip(text.toHtmlEscaped());
        if (!role.isEmpty()) item->setData(Qt::UserRole, role);
        table_->setItem(row, col, item);
    };
    cell(0, hms(r.timestamp));
    cell(1, qs(r.target_label));
    cell(2, qs(r.actual_path));
    int dns_ms = -1;
    for (const auto& st : r.stages) {
        if (st.name == "dns" || st.name == "dns_proxy") { dns_ms = static_cast<int>(st.duration_ms); break; }
    }
    cell(3, dns_ms >= 0 ? QString::number(dns_ms) + QStringLiteral(" ms") : QStringLiteral("—"));
    cell(4, r.icmp_interpretation.empty() ? QStringLiteral("—") : qs(r.icmp_interpretation).split(' ').first());
    cell(5, r.tcp_connect_ms ? opt_ms(r.tcp_connect_ms) : QStringLiteral("—"));
    cell(6, r.http_status ? QString::number(*r.http_status) : QStringLiteral("—"));
    cell(7, r.http_ttfb_ms ? opt_ms(r.http_ttfb_ms) : QStringLiteral("—"));
    cell(8, outcome(r), outcome_role(r));
    QStringList notes;
    if (!r.error.message.empty()) notes << qs(r.error.message);
    if (!r.icmp_interpretation.empty()) notes << qs(r.icmp_interpretation);
    cell(9, notes.empty() ? QStringLiteral("—") : notes.join(QStringLiteral(" · ")));
    table_->set_empty(false);
    table_->scrollToBottom();
}

void MainWindow::set_status_text(const QString& head, const QString& summary, const QString& foot,
                                 const QString& pill, const QString& pill_role) {
    status_head_->setText(head);
    caption(status_summary_, summary);
    caption(status_foot_, foot);
    status_pill_->setText(pill);
    const Ink tone = pill_role == "pillOk" ? Ink::Success : pill_role == "pillErr" ? Ink::Danger :
                     pill_role == "pillWarn" ? Ink::Warning : Ink::Accent;
    island_->set_status(running_ ? pill : (tone == Ink::Accent ? QStringLiteral("诊断就绪") : head), tone, running_);
}

QStringList MainWindow::time_labels(std::chrono::seconds window) const {
    const auto now = core::Clock::now();
    QStringList out;
    for (int i = 0; i <= 5; ++i) {
        const auto tp = now - window + std::chrono::seconds(static_cast<long long>(window.count()) * i / 5);
        out << hms(tp);
    }
    return out;
}

void MainWindow::refresh_kpi() {
    const auto window = std::chrono::seconds(window_seconds_);
    const auto now = core::Clock::now();
    const auto s = session_.summary(window, {}, {}, now);
    const auto groups = session_.grouped_stats(window, now).size();
    latency_panel_->setCurrentIndex(groups > 1 ? 1 : 0);
    if (groups > 1) {
        grouping_caption_->setText(QStringLiteral("按目标与路径分为 %1 组").arg(groups));
    }
    const QString unknown = QStringLiteral("未知");
    const QStringList values{opt_pct(s.success_rate), opt_ms(s.p50_ms), opt_ms(s.p95_ms),
                             opt_pct(s.loss_rate), opt_ms(s.jitter_ms)};
    const QStringList hints{
        QStringLiteral("%1 / %2 成功").arg(s.successes).arg(s.samples),
        s.p50_ms ? QStringLiteral("成功样本中位数") : QStringLiteral("至少 3 个成功样本"),
        s.p95_ms ? QStringLiteral("第 95 百分位") : QStringLiteral("至少 3 个成功样本"),
        QStringLiteral("ICMP 收发统计"), QStringLiteral("相邻 RTT 波动")
    };
    for (int i = 0; i < 5; ++i) {
        const bool empty = !s.samples;
        const QString value = empty ? QStringLiteral("—") : values[i];
        auto* metric = kpi_values_[i];
        metric->setText(value);
        metric->setToolTip(values[i] + QStringLiteral(" · 近 ") + range_label(window_seconds_));
        set_style_property(metric, "missing", empty || value == unknown);
        set_style_property(metric, "longValue", value.size() > 7);
        caption(kpi_hints_[i], hints[i]);
    }
}

void MainWindow::refresh_charts() {
    const auto labels = time_labels(std::chrono::seconds(window_seconds_));
    const auto win_txt = QStringLiteral("近 ") + range_label(window_seconds_) + QStringLiteral(" · ") + (show_p95_ ? QStringLiteral("p95") : QStringLiteral("p50"));
    QStringList ids;
    for (const auto& id : session_.target_ids()) ids << qs(id);
    auto update_combo = [&ids](QComboBox* combo) {
        const QString prev = combo->currentText();
        const QSignalBlocker blocker(combo);
        QStringList shown;
        for (int i = 0; i < combo->count(); ++i) shown << combo->itemText(i);
        if (ids != shown) {
            combo->clear();
            combo->addItems(ids);
            combo->setCurrentIndex(qMax(0, combo->findText(prev)));
        }
        combo->setEnabled(!ids.empty());
        combo->setToolTip(combo->currentText().toHtmlEscaped());
    };
    update_combo(overview_target_);
    update_combo(compare_target_);

    // Both selectors are synchronized. Compute percentiles only once per refresh.
    const std::string target = overview_target_->currentText().toStdString();
    TrendChart::State state = TrendChart::State::Normal;
    QString message;
    if (running_) { state = TrendChart::State::Loading; message = QStringLiteral("正在采集各条路径的延迟数据"); }
    else if (session_.results().empty()) { state = TrendChart::State::Empty; message = QStringLiteral("点击「开始诊断」，采集第一条样本"); }
    const auto chart_now = core::Clock::now();
    auto series = session_.chart_series(target, std::chrono::seconds(window_seconds_), chart_now);
    if (state == TrendChart::State::Normal && series.empty()) {
        state = TrendChart::State::Empty;
        const auto stats = session_.summary(std::chrono::seconds(window_seconds_), target, {}, chart_now);
        if (!stats.samples) {
            message = QStringLiteral("当前时段没有样本，试试更长的时间范围");
        } else if (stats.successes) {
            message = QStringLiteral("同一目标与路径至少需要 3 条有效样本才会显示趋势");
        } else if (stats.error_counts.size() == 1 && stats.error_counts.contains(error_code_name(core::ErrorCode::Cancelled))) {
            message = QStringLiteral("诊断已取消，当前目标暂无延迟样本");
        } else {
            state = TrendChart::State::Error;
            message = QStringLiteral("当前目标的探测均失败，请查看详细结果");
        }
    }
    QStringList x_labels = labels;
    QString range_txt = win_txt;
    double min_t = 1e18;
    double max_t = -1e18;
    for (const auto& s : series) {
        for (const auto& pt : s.points) {
            min_t = qMin(min_t, pt.t_sec);
            max_t = qMax(max_t, pt.t_sec);
        }
    }
    if (max_t >= min_t) {
        const auto base = chart_now - std::chrono::seconds(window_seconds_);
        if (max_t - min_t < 1.0) { const double mid = (min_t + max_t) / 2.0; min_t = mid - 0.5; max_t = mid + 0.5; }
        const bool fine = (max_t - min_t) < 10.0;
        x_labels.clear();
        for (int i = 0; i <= 5; ++i) {
            const double t = min_t + (max_t - min_t) * static_cast<double>(i) / 5.0;
            const auto tp = base + std::chrono::milliseconds(static_cast<long long>(t * 1000.0));
            x_labels << (fine ? hms_tenths(tp) : hms(tp));
        }
        range_txt = QStringLiteral("近 %1 · %2 · 数据段 %3–%4")
            .arg(range_label(window_seconds_), show_p95_ ? QStringLiteral("p95") : QStringLiteral("p50"),
                 x_labels.first(), x_labels.last());
    }
    const auto title = QStringLiteral("延迟趋势（按路径分组）");
    overview_chart_->set_chart(title, range_txt, x_labels, series, show_p95_, state, message);
    compare_chart_->set_chart(title, range_txt, x_labels, std::move(series), show_p95_, state, message);
}

void MainWindow::refresh_group_cards() {
    auto* holder = new QWidget;
    auto* lay = new QVBoxLayout(holder);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(10);
    const auto selected = compare_target_->currentText().toStdString();
    const auto groups = session_.grouped_stats(std::chrono::seconds(window_seconds_));
    int matching = 0;
    for (const auto& g : groups) {
        if (g.target_id != selected) continue;
        ++matching;
        auto* card = new DeckCard(holder);
        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(17, 14, 17, 14);
        cl->setSpacing(11);
        auto* head = new QHBoxLayout;
        head->setSpacing(9);
        const bool direct = g.path == core::ProbePathKind::Direct;
        const bool http = g.path == core::ProbePathKind::HttpProxy;
        const QString path = direct ? QStringLiteral("直连") : http ? QStringLiteral("HTTP 代理") : QStringLiteral("SOCKS5 代理");
        const char* role = direct ? "pillInfo" : http ? "pillWarn" : "pillOk";
        head->addWidget(label(path, role, card));
        head->addWidget(elided(qs(g.target_id), "strong", card), 2);
        head->addWidget(elided(qs(g.actual_path), "muted", card), 3);
        head->addWidget(label(QStringLiteral("%1 / %2 成功").arg(g.successes).arg(g.samples), "body", card));
        cl->addLayout(head);
        auto* row = new QHBoxLayout;
        row->setSpacing(15);
        const QStringList vals{QString::number(g.success_rate * 100.0, 'f', 1) + QStringLiteral("%"),
                               opt_ms(g.p50_ms), opt_ms(g.p95_ms), opt_pct(g.loss_rate), opt_ms(g.jitter_ms)};
        const QStringList keys{"成功率", "延迟 p50", "延迟 p95", "丢包率", "抖动"};
        for (int i = 0; i < 5; ++i) {
            if (i) {
                auto* line = card_frame(card, "divider");
                line->setFixedWidth(1);
                row->addWidget(line);
            }
            auto* metric = new QVBoxLayout;
            metric->setSpacing(2);
            metric->addWidget(label(keys[i], "muted", card));
            metric->addWidget(label(vals[i], "cardTitle", card));
            row->addLayout(metric, 1);
        }
        cl->addLayout(row);
        if (!g.error_counts.empty()) {
            QStringList errs;
            for (const auto& [k, v] : g.error_counts) errs << QStringLiteral("%1 × %2").arg(qs(k)).arg(v);
            cl->addWidget(paragraph(QStringLiteral("错误分布  ") + errs.join(QStringLiteral(" · ")), "error", card));
        }
        lay->addWidget(card);
    }
    group_count_->setText(QStringLiteral("%1 组").arg(matching));
    if (!matching) {
        lay->addWidget(empty_panel(holder, Glyph::Compare, QStringLiteral("暂时没有可对比的路径"),
                                   QStringLiteral("在总览中选择多条路径，或扩大统计时间范围。")));
    } else {
        lay->addStretch(1);
    }
    auto* bar = compare_cards_area_->verticalScrollBar();
    const int pos = bar->value();
    compare_cards_area_->setWidget(holder);
    holder->setAutoFillBackground(false);
    bar->setValue(pos);
}

void MainWindow::refresh_overview() {
    refresh_kpi();
    refresh_charts();
    update_actions();
    if (pages_->currentIndex() == 1) refresh_group_cards();
}

void MainWindow::refresh_snapshot() {
    if (snapshot_loading_) return;
    snapshot_loading_ = true;
    caption(snapshot_time_, QStringLiteral("正在读取本机网络信息…"));
    local_tasks_.submit([token = snapshot_request_] {
        return platform::make_probe_backend_win32()->snapshot(token);
    }, [this](core::Result<core::SystemSnapshot> snap) {
        display_snapshot(std::move(snap));
    });
}

void MainWindow::display_snapshot(core::Result<core::SystemSnapshot> snap) {
    snapshot_loading_ = false;
    snapshot_valid_ = snap.ok();
    if (snapshot_valid_) {
        snapshot_ = std::move(snap.value());
        caption(snapshot_time_, QStringLiteral("采集于 %1  ·  IP 和 MAC 已脱敏，代理凭据已移除")
                .arg(local_time(snapshot_.timestamp).toString(QStringLiteral("HH:mm:ss"))));
        compact_snapshot_area_->setWidget(build_snapshot_compact(snapshot_, dark_theme_, compact_snapshot_area_));
        snapshot_detail_area_->setWidget(build_snapshot_detail(snapshot_, dark_theme_, snapshot_detail_area_));
    } else {
        caption(snapshot_time_, QStringLiteral("无法读取快照，请刷新重试"));
        for (auto* area : {compact_snapshot_area_, snapshot_detail_area_}) {
            area->setWidget(paragraph(qs(snap.error().message), "error", area));
        }
    }
    for (auto* area : {compact_snapshot_area_, snapshot_detail_area_}) area->widget()->setAutoFillBackground(false);
    if (snapshot_notify_) {
        snapshot_notify_ = false;
        island_->notify(snapshot_valid_ ? QStringLiteral("快照已更新") : QStringLiteral("快照读取失败"),
                        snapshot_valid_ ? Ink::Success : Ink::Danger);
    }
    if (copy_pending_) {
        copy_pending_ = false;
        if (snapshot_valid_) copy_snapshot();
        else warning(this, QStringLiteral("快照失败"), QStringLiteral("无法读取系统快照"));
    }
}

void MainWindow::copy_snapshot() {
    if (snapshot_loading_ || !snapshot_valid_) {
        copy_pending_ = true;
        refresh_snapshot();
        return;
    }
    QApplication::clipboard()->setText(snapshot_plain_summary(snapshot_));
    island_->notify(QStringLiteral("已复制脱敏摘要"));
}

void MainWindow::clear_results() {
    if (running_ || session_.results().empty()) return;
    transition_->play(TransitionLayer::Effect::Dissolve, table_->viewport());
    session_.clear();
    run_ok_ = run_fail_ = 0;
    run_progress_.start(0);
    history_warn_->hide();
    table_->setRowCount(0);
    table_->set_empty(true);
    refresh_overview();
    set_status_text(QStringLiteral("等待诊断"), QStringLiteral("会话结果已清空"),
                    QStringLiteral("本地历史不受影响"), QStringLiteral("已就绪"), "pillInfo");
}

void MainWindow::export_csv() { export_results(false, false); }
void MainWindow::export_json() { export_results(false, true); }
void MainWindow::export_history_csv() { export_results(true, false); }
void MainWindow::export_history_json() { export_results(true, true); }

void MainWindow::export_results(bool history, bool json) {
    const auto format = json ? QStringLiteral("JSON") : QStringLiteral("CSV");
    const auto title = (history ? QStringLiteral("导出历史 ") : QStringLiteral("导出会话 ")) + format;
    const QString path = QFileDialog::getSaveFileName(this, title, {},
                          QStringLiteral("%1 (*.%2)").arg(format, format.toLower()));
    if (!path.isEmpty()) write_export(history, json, path);
}

void MainWindow::write_export(bool history, bool json, const QString& path) {
    if (exporting_ || history_clearing_) return;
    exporting_ = true;
    update_actions();
    // Capture session rows now. History exports reload all matching rows on the
    // serial worker, independent of search text or the 300-row display limit.
    auto results = history ? std::vector<core::ProbeResult>{} : session_.results();
    local_tasks_.submit([store = history_store_.get(), history, json, results = std::move(results),
                         file = std::filesystem::path(path.toStdWString())]() mutable -> core::Result<void> {
        auto check = storage::validate_export_path(file, store->file());
        if (!check.ok()) return check;
        if (history) {
            auto read = store->load_checked(24h * 365);
            if (!read.ok()) return read.error();
            if (read->results.empty()) return core::make_error(core::ErrorCode::Internal, "export",
                "no valid history records, please refresh");
            results = std::move(read->results);
        }
        return json ? storage::export_json(results, file) : storage::export_csv(results, file);
    }, [this, json](core::Result<void> result) {
        exporting_ = false;
        update_actions();
        if (!result.ok()) {
            const auto msg = result.error().code == core::ErrorCode::InvalidArgument
                ? QStringLiteral("导出位置不可用，请选择本地历史文件以外的路径。")
                : qs(result.error().message);
            warning(this, QStringLiteral("导出失败"), msg);
        } else {
            island_->notify(json ? QStringLiteral("JSON 已导出") : QStringLiteral("CSV 已导出"));
        }
    });
}

void MainWindow::refresh_history() { load_history(false); }

void MainWindow::load_history(bool notify) {
    if (history_clearing_) return;
    history_request_.cancel();
    history_request_ = core::CancellationToken{};
    history_loading_ = true;
    history_error_.clear();
    history_table_->set_history_state(ResultTable::HistoryState::Loading);
    caption(history_count_, QStringLiteral("读取中…"));
    update_actions();
    const auto token = history_request_;
    local_tasks_.submit([store = history_store_.get(), token] {
        return store->load_checked(24h * 365, 300, token);
    }, [this, token, notify](core::Result<storage::HistoryRead> read) {
        // A queued completion may arrive after a new request or a page change.
        if (token.is_cancelled()) return;
        history_loading_ = false;
        if (!read.ok()) {
            history_error_ = qs(read.error().message);
            display_history({});
            island_->notify(QStringLiteral("无法读取本地历史"), Ink::Danger);
            return;
        }
        display_history(read.value());
        if (history_skipped_) {
            island_->notify(QStringLiteral("已跳过 %1 条无效记录").arg(history_skipped_), Ink::Danger);
        } else if (notify) {
            island_->notify(QStringLiteral("记录已刷新"));
        }
    });
}

void MainWindow::display_history(const storage::HistoryRead& read) {
    history_total_ = read.total;
    history_skipped_ = read.skipped;
    const int shown = static_cast<int>(read.results.size());
    history_table_->setUpdatesEnabled(false);
    history_table_->set_history_state(history_error_.isEmpty() ? ResultTable::HistoryState::Ready
                                                               : ResultTable::HistoryState::Failed);
    history_table_->setRowCount(shown);
    const auto zone = QTimeZone::systemTimeZone();
    for (int row = 0; row < shown; ++row) {
        const auto& r = read.results[read.results.size() - 1 - row];
        const auto ms = std::chrono::duration_cast<core::Milliseconds>(r.timestamp.time_since_epoch()).count();
        const QStringList vals{QDateTime::fromMSecsSinceEpoch(ms, zone).toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")),
            qs(r.target_label), qs(r.actual_path), outcome(r),
            r.http_status ? QString::number(*r.http_status) : QStringLiteral("—"),
            r.error.message.empty() ? QStringLiteral("—") : qs(r.error.message)};
        for (int col = 0; col < vals.size(); ++col) {
            auto* item = new QTableWidgetItem(vals[col]);
            item->setToolTip(vals[col].toHtmlEscaped());
            if (col == 3) item->setData(Qt::UserRole, outcome_role(r));
            history_table_->setItem(row, col, item);
        }
    }
    filter_history();
    history_table_->setUpdatesEnabled(true);
    update_actions();
}

void MainWindow::filter_history() {
    const auto query = history_search_->text().trimmed();
    int visible = 0;
    for (int row = 0; row < history_table_->rowCount(); ++row) {
        bool match = query.isEmpty();
        for (int col = 0; col < history_table_->columnCount() && !match; ++col)
            match = history_table_->item(row, col)->text().contains(query, Qt::CaseInsensitive);
        history_table_->setRowHidden(row, !match);
        if (match) ++visible;
    }
    history_table_->set_empty(visible == 0, !query.isEmpty());
    if (history_loading_) return;
    if (!history_error_.isEmpty()) {
        history_count_->setText(QStringLiteral("读取失败"));
        history_count_->setToolTip(history_error_.toHtmlEscaped());
        return;
    }
    history_count_->setText(query.isEmpty() ? QStringLiteral("%1 条").arg(history_total_)
                                             : QStringLiteral("匹配 %1 条").arg(visible));
    QString details = QStringLiteral("近 365 天共 %1 条，列表显示最近 %2 条")
        .arg(history_total_).arg(history_table_->rowCount());
    if (history_skipped_) details += QStringLiteral("，跳过 %1 条无效记录").arg(history_skipped_);
    history_count_->setToolTip(details);
}

void MainWindow::clear_local_history() {
    if (running_ || exporting_ || history_clearing_ || !confirm_history_removal(this)) return;
    history_request_.cancel();
    history_loading_ = false;
    history_clearing_ = true;
    update_actions();
    local_tasks_.submit([file = history_store_->file()]() -> core::Result<bool> {
        std::error_code ec;
        if (!std::filesystem::exists(file, ec) && !ec) return false;
        if (std::filesystem::is_regular_file(file, ec)) {
            const bool removed = std::filesystem::remove(file, ec);
            if (!ec) return removed;
        }
        return core::make_error(core::ErrorCode::Internal, "history", "cannot clear history", ec.value());
    }, [this](core::Result<bool> result) {
        history_clearing_ = false;
        if (!result.ok()) {
            update_actions();
            warning(this, QStringLiteral("无法清空历史记录"), QStringLiteral("请确认本地历史文件可以写入，然后重试。"));
            if (pages_->currentIndex() == 3) refresh_history();
            return;
        }
        history_error_.clear();
        display_history({});
        island_->notify(result.value() ? QStringLiteral("本地历史已清空") : QStringLiteral("没有本地历史"));
    });
}

} // namespace netscope::gui
