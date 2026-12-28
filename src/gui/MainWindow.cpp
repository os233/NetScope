#include "MainWindow.hpp"
#include "Engine.hpp"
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
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QFileDialog>
#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QProgressBar>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSet>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyle>
#include <QStyleFactory>
#include <QTimeZone>
#include <QTabWidget>
#include <QTableWidget>
#include <QTableWidgetItem>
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

QLabel* label(const QString& text, const QString& role, QWidget* parent) {
    auto* lb = new QLabel(text, parent);
    lb->setProperty("role", role);
    return lb;
}

QFrame* card_frame(QWidget* parent, const char* name = "card") {
    auto* f = new QFrame(parent);
    f->setObjectName(name);
    return f;
}

void set_role(QWidget* w, const QString& name, const QString& value) {
    w->setProperty(name.toUtf8().constData(), value);
    w->style()->unpolish(w);
    w->style()->polish(w);
}

void set_elided(QLabel* lb, const QString& text) {
    const QString shown = text.size() > 46 ? (text.left(44) + QStringLiteral("…")) : text;
    lb->setText(shown);
    lb->setToolTip(text);
}

} // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent),
    history_store_(std::make_unique<storage::HistoryStore>(storage::default_data_dir())) {
    setWindowTitle(QStringLiteral("NetScope 0.2 - Windows 只读网络诊断"));
    setMinimumSize(900, 600);
    resize(1560, 900);
    setMinimumSize(920, 600);
    build_ui();
    central_->setMinimumSize(0, 0);
    side_->setMinimumWidth(0);
    apply_theme(false);
    compact_ = true; // force initial wide-layout sync
    update_compact_layout();
    refresh_overview();
    refresh_snapshot();
    connect(this, &MainWindow::result_ready, this, &MainWindow::on_result_ready, Qt::QueuedConnection);
    connect(this, &MainWindow::probe_finished, this, &MainWindow::on_finished, Qt::QueuedConnection);
}

MainWindow::~MainWindow() {
    if (token_) token_->cancel();
    if (worker_.joinable()) worker_.join();
}

void MainWindow::closeEvent(QCloseEvent* event) {
    if (running_) cancel_probe_if_running();
    QMainWindow::closeEvent(event);
}

void MainWindow::build_ui() {
    central_ = new QWidget(this);
    central_->setObjectName("central");
    auto* root = new QHBoxLayout(central_);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);

    side_ = card_frame(central_, "side");
    side_->setFixedWidth(208);
    auto* side_lay = new QVBoxLayout(side_);
    side_lay->setContentsMargins(14, 14, 14, 14);
    side_lay->setSpacing(5);

    auto* brand = new QHBoxLayout();
    brand->setSpacing(9);
    auto* icon = label(QStringLiteral("N"), "statusHead", side_);
    icon->setFixedSize(28, 28);
    icon->setAlignment(Qt::AlignCenter);
    icon->setObjectName("brandIcon");
    brand->addWidget(icon);
    brand->addWidget(label(QStringLiteral("NetScope"), "title", side_));
    brand->addWidget(label(QStringLiteral("v0.2"), "cap", side_));
    brand->addStretch(1);
    auto* brand_w = new QWidget(side_);
    brand_w->setLayout(brand);
    side_lay->addWidget(brand_w);

    auto* cap = label(QStringLiteral("工作台"), "cap", side_);
    cap->setContentsMargins(8, 10, 0, 2);
    side_lay->addWidget(cap);

    const QStringList nav_full = {QStringLiteral("总览"), QStringLiteral("路径对比"),
                                  QStringLiteral("系统快照"), QStringLiteral("历史记录"), QStringLiteral("设置与隐私")};
    for (int i = 0; i < 5; ++i) {
        nav_buttons_[i] = new QPushButton(nav_full[i], side_);
        nav_buttons_[i]->setToolTip(nav_full[i]);
        set_role(nav_buttons_[i], "role", "nav");
        set_role(nav_buttons_[i], "active", i == 0 ? "true" : "false");
        nav_buttons_[i]->setCursor(Qt::PointingHandCursor);
        side_lay->addWidget(nav_buttons_[i]);
        connect(nav_buttons_[i], &QPushButton::clicked, this, [this, i] { select_view(i); });
    }
    side_lay->addStretch(1);

    auto* foot = card_frame(side_, "sideFoot");
    auto* foot_lay = new QVBoxLayout(foot);
    foot_lay->setContentsMargins(11, 10, 11, 10);
    foot_lay->setSpacing(6);
    foot_lay->addWidget(label(QStringLiteral("只读诊断 · 不修改网络"), "pillOk", foot));
    foot_lay->addWidget(label(QStringLiteral("本地样本 · 不上传数据"), "cap", foot));
    theme_row_ = new QHBoxLayout();
    theme_row_->setSpacing(4);
    light_btn_ = new QPushButton(QStringLiteral("浅色"), foot);
    dark_btn_ = new QPushButton(QStringLiteral("深色"), foot);
    for (auto* b : {light_btn_, dark_btn_}) {
        set_role(b, "role", "seg");
        b->setCheckable(true);
        theme_row_->addWidget(b);
    }
    light_btn_->setChecked(true);
    foot_lay->addLayout(theme_row_);
    side_lay->addWidget(foot);

    right_ = new QVBoxLayout();
    right_->setContentsMargins(0, 0, 0, 0);
    right_->setSpacing(0);

    auto* header = card_frame(central_, "header");
    header->setFixedHeight(64);
    auto* head_lay = new QHBoxLayout(header);
    head_lay->setContentsMargins(20, 8, 20, 8);
    head_lay->setSpacing(12);
    auto* titles = new QVBoxLayout();
    titles->setSpacing(1);
    page_title_ = label(QStringLiteral("实时总览"), "title", header);
    page_sub_ = label(QStringLiteral("只读诊断 · 全部指标由真实样本计算"), "sub", header);
    titles->addWidget(page_title_);
    titles->addWidget(page_sub_);
    head_lay->addLayout(titles, 1);
    export_btn_ = new QPushButton(QStringLiteral("导出"), header);
    primary_btn_ = new QPushButton(QStringLiteral("开始诊断"), header);
    set_role(primary_btn_, "role", "primary");
    primary_btn_->setMinimumWidth(108);
    head_lay->addWidget(export_btn_);
    head_lay->addWidget(primary_btn_);
    right_->addWidget(header);

    pages_ = new QStackedWidget(central_);
    pages_->addWidget(build_overview());
    pages_->addWidget(build_compare());
    pages_->addWidget(build_snapshot_view());
    pages_->addWidget(build_history_view());
    pages_->addWidget(build_settings_view());
    right_->addWidget(pages_, 1);
    pages_scroll_ = new QScrollArea(central_);
    pages_scroll_->setFrameShape(QFrame::NoFrame);
    pages_scroll_->setWidgetResizable(true);
    pages_scroll_->setMinimumSize(0, 0);

    root->addWidget(side_);
    root->addLayout(right_, 1);
    setCentralWidget(central_);

    connect(primary_btn_, &QPushButton::clicked, this, &MainWindow::start_or_cancel);
    connect(export_btn_, &QPushButton::clicked, this, &MainWindow::export_csv);
    connect(light_btn_, &QPushButton::clicked, this, [this] { set_dark_theme(false); });
    connect(dark_btn_, &QPushButton::clicked, this, [this] { set_dark_theme(true); });
    connect(window_group_, &QButtonGroup::idClicked, this, &MainWindow::set_window_seconds);
    connect(metric_group_, &QButtonGroup::idClicked, this, &MainWindow::set_show_p95);
}

QWidget* MainWindow::build_overview() {
    auto* page = new QWidget(pages_);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(11);

    // Compact config bar
    auto* cfg = card_frame(page, "configBar");
    cfg_grid_ = new QGridLayout(cfg);
    cfg_grid_->setContentsMargins(12, 9, 12, 9);
    cfg_grid_->setHorizontalSpacing(11);
    cfg_grid_->setVerticalSpacing(0);

    auto add_field = [&](const QString& title, QWidget* widget, int /*stretch*/ = 1) {
        auto* w = new QWidget(cfg);
        auto* v = new QVBoxLayout(w);
        v->setContentsMargins(0, 0, 0, 0);
        v->setSpacing(3);
        v->addWidget(label(title, "kpiLabel", w));
        v->addWidget(widget);
        return w;
    };
    target_edit_ = new QLineEdit(QStringLiteral("127.0.0.1:8080"), cfg);
    target_edit_->setToolTip(QStringLiteral("支持多目标，逗号/空格分隔；默认不访问公网"));
    cfg_target_ = add_field(QStringLiteral("诊断目标（多目标逗号分隔）"), target_edit_, 3);
    url_edit_ = new QLineEdit(cfg);
    url_edit_->setPlaceholderText(QStringLiteral("留空自动推导"));
    cfg_url_ = add_field(QStringLiteral("HTTP(S) URL"), url_edit_, 3);

    auto* proxy_box = new QWidget(cfg);
    auto* proxy_lay = new QVBoxLayout(proxy_box);
    proxy_lay->setContentsMargins(0, 0, 0, 0);
    proxy_lay->setSpacing(3);
    proxy_lay->addWidget(label(QStringLiteral("显式路径（可多选对比）"), "kpiLabel", proxy_box));
    auto* chips = new QHBoxLayout();
    chips->setSpacing(5);
    direct_chip_ = new QPushButton(QStringLiteral("直连"), proxy_box);
    http_chip_ = new QPushButton(QStringLiteral("HTTP 代理"), proxy_box);
    socks_chip_ = new QPushButton(QStringLiteral("SOCKS5 代理"), proxy_box);
    for (auto* b : {direct_chip_, http_chip_, socks_chip_}) {
        set_role(b, "role", "chip");
        b->setCheckable(true);
        chips->addWidget(b);
    }
    direct_chip_->setChecked(true);
    proxy_lay->addLayout(chips);
    cfg_proxy_ = proxy_box;

    http_proxy_edit_ = new QLineEdit(cfg);
    http_proxy_edit_->setPlaceholderText(QStringLiteral("http://host:port"));
    socks5_proxy_edit_ = new QLineEdit(cfg);
    socks5_proxy_edit_->setPlaceholderText(QStringLiteral("socks5://host:port"));
    auto* addr_box = new QWidget(cfg);
    auto* addr_lay = new QVBoxLayout(addr_box);
    addr_lay->setContentsMargins(0, 0, 0, 0);
    addr_lay->setSpacing(3);
    addr_lay->addWidget(label(QStringLiteral("代理地址（失败不回退）"), "kpiLabel", addr_box));
    auto* addr_row = new QHBoxLayout();
    addr_row->setSpacing(5);
    addr_row->addWidget(http_proxy_edit_, 1);
    addr_row->addWidget(socks5_proxy_edit_, 1);
    addr_lay->addLayout(addr_row);
    cfg_addr_ = addr_box;

    timeout_spin_ = new QSpinBox(cfg);
    timeout_spin_->setRange(200, 60000);
    timeout_spin_->setValue(3000);
    timeout_spin_->setSuffix(QStringLiteral(" ms"));
    cfg_timeout_ = add_field(QStringLiteral("超时"), timeout_spin_, 1);
    icmp_samples_spin_ = new QSpinBox(cfg);
    icmp_samples_spin_->setRange(1, 20);
    icmp_samples_spin_->setValue(3);
    icmp_samples_spin_->setSuffix(QStringLiteral(" 次"));
    cfg_icmp_ = add_field(QStringLiteral("ICMP 样本/次"), icmp_samples_spin_, 1);
    concurrency_spin_ = new QSpinBox(cfg);
    concurrency_spin_->setRange(1, 16);
    concurrency_spin_->setValue(4);
    cfg_concurrency_ = add_field(QStringLiteral("并发"), concurrency_spin_, 1);

    auto* toggle_box = new QWidget(cfg);
    auto* toggle_lay = new QVBoxLayout(toggle_box);
    toggle_lay->setContentsMargins(0, 0, 0, 0);
    toggle_lay->addSpacing(14);
    public_check_ = new QCheckBox(QStringLiteral("允许公网（低频）"), toggle_box);
    toggle_lay->addWidget(public_check_);
    toggle_lay->addStretch(1);
    cfg_public_ = toggle_box;
    lay->addWidget(cfg);

    // Auto-select proxy chip on typing, clear chip if text removed.
    connect(http_proxy_edit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (!text.trimmed().isEmpty()) http_chip_->setChecked(true);
    });
    connect(socks5_proxy_edit_, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (!text.trimmed().isEmpty()) socks_chip_->setChecked(true);
    });

    // Progress row
    auto* prog_row = new QHBoxLayout();
    prog_row->setSpacing(10);
    progress_ = new QProgressBar(page);
    progress_->setRange(0, 100);
    progress_->setValue(0);
    progress_->setVisible(false);
    prog_row->addWidget(progress_, 1);
    lay->addLayout(prog_row);
    history_warn_ = label({}, "pillErr", page);
    history_warn_->setWordWrap(true);
    history_warn_->setVisible(false);
    lay->addWidget(history_warn_);

    // KPI row
    kpi_grid_ = new QGridLayout();
    kpi_grid_->setHorizontalSpacing(10);
    kpi_grid_->setVerticalSpacing(8);
    auto* status = card_frame(page, "statusCard");
    status_card_ = status;
    status->setFixedWidth(340);
    auto* st_lay = new QVBoxLayout(status);
    st_lay->setContentsMargins(15, 12, 15, 12);
    st_lay->setSpacing(4);
    auto* st_head = new QHBoxLayout();
    st_head->setSpacing(8);
    status_head_ = label(QStringLiteral("等待诊断"), "statusHead", status);
    status_pill_ = label(QStringLiteral("就绪"), "pillInfo", status);
    st_head->addWidget(status_head_);
    st_head->addWidget(status_pill_, 0, Qt::AlignRight);
    st_lay->addLayout(st_head);
    status_summary_ = label(QStringLiteral("尚未开始探测"), "cap", status);
    status_foot_ = label(QStringLiteral("实际路径：直连不能绕过系统级 TUN"), "muted", status);
    st_lay->addWidget(status_summary_);
    st_lay->addWidget(status_foot_);
    st_lay->addStretch(1);

    auto* metrics = card_frame(page, "metricPanel");
    auto* met_lay = new QHBoxLayout(metrics);
    met_lay->setContentsMargins(0, 0, 0, 0);
    met_lay->setSpacing(0);
    const QStringList names = {QStringLiteral("成功率"), QStringLiteral("延迟 p50"),
                               QStringLiteral("延迟 p95"), QStringLiteral("丢包"), QStringLiteral("抖动")};
    for (int i = 0; i < 5; ++i) {
        auto* cell = new QWidget(metrics);
        auto* cell_lay = new QVBoxLayout(cell);
        cell_lay->setContentsMargins(13, 11, 13, 11);
        cell_lay->setSpacing(3);
        cell_lay->addWidget(label(names[i], "kpiLabel", cell));
        kpi_values_[i] = label(QStringLiteral("未知"), "kpiValue", cell);
        cell_lay->addWidget(kpi_values_[i]);
        kpi_hints_[i] = label(QStringLiteral("—"), "muted", cell);
        cell_lay->addWidget(kpi_hints_[i]);
        cell_lay->addStretch(1);
        if (i > 0) {
            auto* sep = new QFrame(cell);
            sep->setFixedWidth(1);
            sep->setStyleSheet(QStringLiteral("background:%1;").arg(color_hex(tokens(false).borderSoft)));
            met_lay->addWidget(sep);
        }
        met_lay->addWidget(cell, 1);
    }
    metrics_panel_ = metrics;
    lay->addLayout(kpi_grid_);

    // Chart card
    auto* chart_card = card_frame(page);
    auto* ch_lay = new QVBoxLayout(chart_card);
    ch_lay->setContentsMargins(13, 10, 13, 10);
    ch_lay->setSpacing(6);
    auto* ch_head = new QHBoxLayout();
    ch_head->setSpacing(8);
    ch_head->addWidget(label(QStringLiteral("延迟趋势（按目标 × 路径分组）"), "cardTitle", chart_card));
    overview_target_ = new QComboBox(chart_card);
    overview_target_->setMaximumWidth(210);
    overview_target_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    overview_target_->setMinimumContentsLength(8);
    ch_head->addWidget(overview_target_);
    ch_head->addStretch(1);
    window_group_ = new QButtonGroup(this);
    window_group_->setExclusive(true);
    for (int sec : {300, 900, 3600}) {
        QString txt = (sec == 300) ? QStringLiteral("5 分钟") : (sec == 900) ? QStringLiteral("15 分钟") : QStringLiteral("1 小时");
        auto* b = new QPushButton(txt, chart_card);
        set_role(b, "role", "seg");
        b->setCheckable(true);
        b->setChecked(sec == 300);
        window_group_->addButton(b, sec);
        ch_head->addWidget(b);
    }
    metric_group_ = new QButtonGroup(this);
    metric_group_->setExclusive(true);
    for (int m = 0; m < 2; ++m) {
        auto* b = new QPushButton(m == 0 ? QStringLiteral("p50") : QStringLiteral("p95"), chart_card);
        set_role(b, "role", "seg");
        b->setCheckable(true);
        b->setChecked(m == 0);
        metric_group_->addButton(b, m);
        ch_head->addWidget(b);
    }
    ch_lay->addLayout(ch_head);
    overview_chart_ = new TrendChart(chart_card);
    overview_chart_->setMinimumHeight(215);
    ch_lay->addWidget(overview_chart_, 1);
    lay->addWidget(chart_card, 2);

    // Bottom: results + snapshot summary
    results_panel_ = card_frame(page);
    auto* res_lay = new QVBoxLayout(results_panel_);
    res_lay->setContentsMargins(12, 10, 12, 10);
    res_lay->setSpacing(7);
    auto* res_head = new QHBoxLayout();
    res_head->addWidget(label(QStringLiteral("详细结果与导出"), "cardTitle", results_panel_));
    res_head->addWidget(label(QStringLiteral("最近会话样本"), "muted", results_panel_));
    res_head->addStretch(1);
    auto* csv_b = new QPushButton(QStringLiteral("导出 CSV"), results_panel_);
    auto* json_b = new QPushButton(QStringLiteral("导出 JSON"), results_panel_);
    auto* clr_b = new QPushButton(QStringLiteral("清空结果"), results_panel_);
    set_role(clr_b, "role", "danger");
    res_head->addWidget(csv_b);
    res_head->addWidget(json_b);
    res_head->addWidget(clr_b);
    res_lay->addLayout(res_head);
    table_ = new QTableWidget(0, 10, results_panel_);
    table_->setHorizontalHeaderLabels({QStringLiteral("时间"), QStringLiteral("目标"), QStringLiteral("实际路径"),
        QStringLiteral("DNS"), QStringLiteral("ICMP"), QStringLiteral("TCP"), QStringLiteral("HTTP"),
        QStringLiteral("响应头耗时"), QStringLiteral("结果"), QStringLiteral("说明")});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    table_->setColumnWidth(0, 72);
    table_->setColumnWidth(1, 150);
    table_->setColumnWidth(2, 280);
    table_->setColumnWidth(3, 54);
    table_->setColumnWidth(4, 56);
    table_->setColumnWidth(5, 58);
    table_->setColumnWidth(6, 52);
    table_->setColumnWidth(7, 62);
    table_->setColumnWidth(8, 96);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    table_->setShowGrid(false);
    table_->setAlternatingRowColors(true);
    res_lay->addWidget(table_, 1);
    res_lay->addWidget(label(QStringLiteral("导出仅包含当前会话脱敏结果快照；本地历史与导出均不上传"), "muted", results_panel_));
    connect(csv_b, &QPushButton::clicked, this, &MainWindow::export_csv);
    connect(json_b, &QPushButton::clicked, this, &MainWindow::export_json);
    clear_results_btn_ = clr_b;
    connect(clr_b, &QPushButton::clicked, this, &MainWindow::clear_results);

    snapshot_panel_ = card_frame(page);
    auto* snap_lay = new QVBoxLayout(snapshot_panel_);
    snap_lay->setContentsMargins(12, 10, 12, 10);
    snap_lay->setSpacing(7);
    auto* sn_head = new QHBoxLayout();
    sn_head->addWidget(label(QStringLiteral("系统快照摘要"), "cardTitle", snapshot_panel_));
    sn_head->addWidget(label(QStringLiteral("已脱敏"), "pillOk", snapshot_panel_));
    sn_head->addStretch(1);
    auto* full_b = new QPushButton(QStringLiteral("完整快照"), snapshot_panel_);
    set_role(full_b, "role", "ghost");
    sn_head->addWidget(full_b);
    snap_lay->addLayout(sn_head);
    compact_snapshot_area_ = new QScrollArea(snapshot_panel_);
    compact_snapshot_area_->setWidgetResizable(true);
    compact_snapshot_area_->setFrameShape(QFrame::NoFrame);
    snap_lay->addWidget(compact_snapshot_area_, 1);
    connect(full_b, &QPushButton::clicked, this, [this] { select_view(2); });

    bottom_wide_ = new QSplitter(Qt::Horizontal, page);
    bottom_wide_->setChildrenCollapsible(false);
    bottom_wide_->addWidget(results_panel_);
    bottom_wide_->addWidget(snapshot_panel_);
    bottom_wide_->setStretchFactor(0, 3);
    bottom_wide_->setStretchFactor(1, 1);
    lay->addWidget(bottom_wide_, 2);

    bottom_tabs_ = new QTabWidget(page);
    bottom_tabs_->addTab(new QWidget(), QStringLiteral("详细结果与导出"));
    bottom_tabs_->addTab(new QWidget(), QStringLiteral("系统快照摘要"));
    bottom_tabs_->setVisible(false);
    lay->addWidget(bottom_tabs_, 2);

    return page;
}

QWidget* MainWindow::build_compare() {
    auto* page = new QWidget(pages_);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(11);
    auto* top = new QHBoxLayout();
    top->addWidget(label(QStringLiteral("路径对比（目标 × 路径分组）"), "title", page));
    top->addWidget(label(QStringLiteral("每条曲线仅统计单一目标 + 单一路径；失败不混入延迟；样本 <3 显示未知"), "muted", page));
    top->addStretch(1);
    compare_target_ = new QComboBox(page);
    compare_target_->setMaximumWidth(220);
    compare_target_->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    compare_target_->setMinimumContentsLength(8);
    top->addWidget(compare_target_);
    lay->addLayout(top);

    auto* chart_card = card_frame(page);
    auto* cl = new QVBoxLayout(chart_card);
    cl->setContentsMargins(12, 10, 12, 10);
    compare_chart_ = new TrendChart(chart_card);
    compare_chart_->setMinimumHeight(210);
    cl->addWidget(compare_chart_, 1);
    lay->addWidget(chart_card, 1);

    lay->addWidget(label(QStringLiteral("分组明细"), "cardTitle", page));
    compare_cards_area_ = new QScrollArea(page);
    compare_cards_area_->setWidgetResizable(true);
    compare_cards_area_->setFrameShape(QFrame::NoFrame);
    lay->addWidget(compare_cards_area_, 2);
    return page;
}

QWidget* MainWindow::build_snapshot_view() {
    auto* page = new QWidget(pages_);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(11);
    auto* banner = card_frame(page, "subtleBox");
    auto* bl = new QHBoxLayout(banner);
    bl->setSpacing(10);
    bl->addWidget(label(QStringLiteral("只读"), "pillOk", banner));
    bl->addWidget(label(QStringLiteral("仅通过系统 API 查看网卡、DNS、默认路由与代理配置；IP / MAC / 凭据已脱敏，不输出原始 JSON，不修改任何系统设置。"), "cap", banner), 1);
    lay->addWidget(banner);

    auto* actions = new QHBoxLayout();
    actions->addWidget(label(QStringLiteral("系统快照"), "title", page));
    actions->addStretch(1);
    auto* refresh_b = new QPushButton(QStringLiteral("刷新快照"), page);
    auto* copy_b = new QPushButton(QStringLiteral("复制脱敏摘要"), page);
    actions->addWidget(refresh_b);
    actions->addWidget(copy_b);
    lay->addLayout(actions);
    connect(refresh_b, &QPushButton::clicked, this, &MainWindow::refresh_snapshot);
    connect(copy_b, &QPushButton::clicked, this, &MainWindow::copy_snapshot);

    snapshot_detail_area_ = new QScrollArea(page);
    snapshot_detail_area_->setWidgetResizable(true);
    snapshot_detail_area_->setFrameShape(QFrame::NoFrame);
    lay->addWidget(snapshot_detail_area_, 1);
    return page;
}

QWidget* MainWindow::build_history_view() {
    auto* page = new QWidget(pages_);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(10);
    auto* head = new QHBoxLayout();
    head->addWidget(label(QStringLiteral("本地会话历史"), "title", page));
    history_count_ = label(QStringLiteral("0 条"), "muted", page);
    head->addWidget(history_count_);
    head->addStretch(1);
    auto* ref_b = new QPushButton(QStringLiteral("刷新"), page);
    auto* csv_b = new QPushButton(QStringLiteral("导出 CSV"), page);
    auto* json_b = new QPushButton(QStringLiteral("导出 JSON"), page);
    head->addWidget(ref_b);
    head->addWidget(csv_b);
    head->addWidget(json_b);
    lay->addLayout(head);
    connect(ref_b, &QPushButton::clicked, this, &MainWindow::refresh_history);
    connect(csv_b, &QPushButton::clicked, this, &MainWindow::export_history_csv);
    connect(json_b, &QPushButton::clicked, this, &MainWindow::export_history_json);

    history_table_ = new QTableWidget(0, 6, page);
    history_table_->setHorizontalHeaderLabels({QStringLiteral("时间"), QStringLiteral("目标"),
        QStringLiteral("实际路径"), QStringLiteral("结果"), QStringLiteral("HTTP"), QStringLiteral("说明")});
    history_table_->horizontalHeader()->setStretchLastSection(true);
    history_table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    history_table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    history_table_->setShowGrid(false);
    history_table_->setAlternatingRowColors(true);
    lay->addWidget(history_table_, 1);
    lay->addWidget(label(QStringLiteral("历史仅保存在本机，不上传任何日志 / IP / 凭据"), "muted", page));
    return page;
}

QWidget* MainWindow::build_settings_view() {
    auto* page = new QWidget(pages_);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(16, 14, 16, 14);
    lay->setSpacing(11);

    auto* net_card = card_frame(page);
    auto* nl = new QVBoxLayout(net_card);
    nl->setContentsMargins(16, 14, 16, 14);
    nl->setSpacing(8);
    nl->addWidget(label(QStringLiteral("探测与网络"), "cardTitle", net_card));
    public_settings_check_ = new QCheckBox(QStringLiteral("允许公网目标（默认关闭，仅低频诊断）"), net_card);
    nl->addWidget(public_settings_check_);
    nl->addWidget(label(QStringLiteral("关闭时仅允许本机 / 私网 / IPv6 ULA 目标；与配置区「允许公网」同步。显式代理失败绝不静默回退直连。"), "muted", net_card));
    connect(public_settings_check_, &QCheckBox::toggled, this, [this](bool on) {
        public_check_->setChecked(on);
    });
    connect(public_check_, &QCheckBox::toggled, this, [this](bool on) {
        public_settings_check_->setChecked(on);
    });
    lay->addWidget(net_card);

    auto* priv_card = card_frame(page);
    auto* pl = new QVBoxLayout(priv_card);
    pl->setContentsMargins(16, 14, 16, 14);
    pl->setSpacing(8);
    pl->addWidget(label(QStringLiteral("隐私与本地数据"), "cardTitle", priv_card));
    history_enabled_check_ = new QCheckBox(QStringLiteral("写入本地会话历史（NDJSON）"), priv_card);
    history_enabled_check_->setChecked(true);
    connect(history_enabled_check_, &QCheckBox::toggled, this, [this](bool on) { history_enabled_ = on; });
    data_dir_label_ = label(QStringLiteral("数据目录：") + qs((history_store_->data_dir()).string()), "cap", priv_card);
    data_dir_label_->setWordWrap(true);
    pl->addWidget(history_enabled_check_);
    pl->addWidget(data_dir_label_);
    pl->addWidget(label(QStringLiteral("不上传日志、IP、代理凭据；所有导出均需手动点击。可用环境变量 NETSCOPE_DATA_DIR 指定隔离目录。"), "muted", priv_card));
    auto* clear_b = new QPushButton(QStringLiteral("清空本地历史文件"), priv_card);
    set_role(clear_b, "role", "danger");
    clear_b->setMaximumWidth(170);
    pl->addWidget(clear_b);
    connect(clear_b, &QPushButton::clicked, this, &MainWindow::clear_local_history);
    lay->addWidget(priv_card);

    auto* lim_card = card_frame(page);
    auto* ll = new QVBoxLayout(lim_card);
    ll->setContentsMargins(16, 14, 16, 14);
    ll->setSpacing(7);
    ll->addWidget(label(QStringLiteral("边界与局限"), "cardTitle", lim_card));
    ll->addWidget(label(QStringLiteral("· 直连仅禁用 WinHTTP 代理继承，不能绕过系统级 TUN / 路由表。"), "cap", lim_card));
    ll->addWidget(label(QStringLiteral("· ICMP 被禁不等于网络不通；ICMP 不经过 HTTP / SOCKS5 代理。"), "cap", lim_card));
    ll->addWidget(label(QStringLiteral("· TLS 证书校验始终开启，不接受自签名或过期证书。"), "cap", lim_card));
    ll->addWidget(label(QStringLiteral("· 只读屏幕/网络诊断，不涉及内存修改、游戏文件改动或反作弊绕过。"), "cap", lim_card));
    ll->addStretch(1);
    lay->addWidget(lim_card, 1);
    return page;
}

void MainWindow::apply_theme(bool dark) {
    dark_theme_ = dark;
    QApplication::setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
    qApp->setPalette(netscope::gui::palette(dark));
    qApp->setStyleSheet(stylesheet(dark));
    set_role(light_btn_, "checked", dark ? "false" : "true");
    set_role(dark_btn_, "checked", dark ? "true" : "false");
    light_btn_->setChecked(!dark);
    dark_btn_->setChecked(dark);
    if (overview_chart_) overview_chart_->set_theme(dark);
    if (compare_chart_) compare_chart_->set_theme(dark);
    if (auto* icon = central_->findChild<QLabel*>("brandIcon")) {
        icon->setStyleSheet(QStringLiteral("background:%1;color:%2;border-radius:7px;font-weight:700;font-size:11pt;")
            .arg(color_hex(tokens(dark).accent), color_hex(tokens(dark).primaryFg)));
    }
    refresh_snapshot();
    refresh_charts();
}

void MainWindow::set_dark_theme(bool dark) { apply_theme(dark); }

void MainWindow::select_view(int index) {
    if (index < 0 || index >= pages_->count()) return;
    pages_->setCurrentIndex(index);
    const QStringList titles = {QStringLiteral("实时总览"), QStringLiteral("路径对比"),
                                QStringLiteral("系统快照"), QStringLiteral("历史记录"), QStringLiteral("设置与隐私")};
    const QStringList subs = {
        QStringLiteral("只读诊断 · 全部指标由真实样本计算"),
        QStringLiteral("按目标 × 显式路径隔离统计，失败不混入延迟"),
        QStringLiteral("人类可读卡片 · IP / MAC / 凭据脱敏"),
        QStringLiteral("本地 NDJSON 历史 · 主动导出"),
        QStringLiteral("公网许可、本地存储与诊断边界")
    };
    page_title_->setText(titles[index]);
    page_sub_->setText(subs[index]);
    for (int i = 0; i < 5; ++i) {
        set_role(nav_buttons_[i], "active", i == index ? "true" : "false");
    }
    if (index == 1) refresh_group_cards();
    if (index == 3) refresh_history();
}

void MainWindow::set_window_seconds(int seconds) { window_seconds_ = seconds; refresh_overview(); }
void MainWindow::set_show_p95(bool p95) { show_p95_ = p95; refresh_charts(); }

void MainWindow::resizeEvent(QResizeEvent* event) {
    QMainWindow::resizeEvent(event);
    update_compact_layout();
}

void MainWindow::update_compact_layout() {
    const bool small = width() < 1200 || height() < 700;
    if (small == compact_) return;
    compact_ = small;
    side_->setFixedWidth(small ? 96 : 208);
    const QStringList full = {QStringLiteral("总览"), QStringLiteral("路径对比"),
                              QStringLiteral("系统快照"), QStringLiteral("历史记录"), QStringLiteral("设置与隐私")};
    const QStringList short_labels = {QStringLiteral("总览"), QStringLiteral("对比"),
                                      QStringLiteral("快照"), QStringLiteral("历史"), QStringLiteral("设置")};
    for (int i = 0; i < 5; ++i) {
        nav_buttons_[i]->setText(small ? short_labels[i] : full[i]);
        nav_buttons_[i]->setToolTip(full[i]);
    }
    for (auto* w : side_->findChildren<QLabel*>()) {
        if (w->objectName() != "brandIcon") w->setVisible(!small);
    }
    if (auto* foot = side_->findChild<QWidget*>("sideFoot")) {
        foot->setVisible(true);
        for (auto* lb : foot->findChildren<QLabel*>()) lb->setVisible(!small);
    }
    if (theme_row_) theme_row_->setDirection(small ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    status_foot_->setVisible(!small);
    status_card_->setMinimumHeight(small ? 70 : 0);
    metrics_panel_->setMinimumHeight(small ? 80 : 0);
    if (auto* lay = status_card_->layout()) {
        lay->setContentsMargins(small ? 10 : 15, small ? 8 : 12, small ? 10 : 15, small ? 8 : 12);
    }
    if (overview_chart_) {
        overview_chart_->set_compact(small);
        overview_chart_->setMinimumHeight(small ? 150 : 215);
    }
    if (compare_chart_) {
        compare_chart_->set_compact(small);
        compare_chart_->setMinimumHeight(small ? 150 : 215);
    }

    // Reflow config and KPI grids so narrow/high-DPI windows never clip fields or numbers.
    cfg_grid_->setHorizontalSpacing(small ? 7 : 11);
    cfg_grid_->setVerticalSpacing(small ? 8 : 0);
    for (int c = 0; c < 8; ++c) cfg_grid_->setColumnStretch(c, 0);
    if (small) {
        cfg_grid_->addWidget(cfg_target_, 0, 0, 1, 2);
        cfg_grid_->addWidget(cfg_proxy_, 0, 2, 1, 2);
        cfg_grid_->addWidget(cfg_public_, 0, 4, 1, 1);
        cfg_grid_->addWidget(cfg_url_, 1, 0, 1, 1);
        cfg_grid_->addWidget(cfg_addr_, 1, 1, 1, 2);
        cfg_grid_->addWidget(cfg_timeout_, 1, 3, 1, 1);
        cfg_grid_->addWidget(cfg_icmp_, 1, 4, 1, 1);
        cfg_grid_->addWidget(cfg_concurrency_, 1, 5, 1, 1);
        for (int c = 0; c < 6; ++c) cfg_grid_->setColumnStretch(c, (c == 0 || c == 2) ? 3 : 2);
        kpi_grid_->addWidget(status_card_, 0, 0);
        kpi_grid_->addWidget(metrics_panel_, 1, 0);
        status_card_->setMinimumWidth(0);
        status_card_->setMaximumWidth(QWIDGETSIZE_MAX);
        for (int i = 0; i < 5; ++i) {
            set_role(kpi_values_[i], "compact", "true");
            kpi_hints_[i]->setVisible(false);
        }
    } else {
        cfg_grid_->addWidget(cfg_target_, 0, 0);
        cfg_grid_->addWidget(cfg_url_, 0, 1);
        cfg_grid_->addWidget(cfg_proxy_, 0, 2);
        cfg_grid_->addWidget(cfg_addr_, 0, 3);
        cfg_grid_->addWidget(cfg_timeout_, 0, 4);
        cfg_grid_->addWidget(cfg_icmp_, 0, 5);
        cfg_grid_->addWidget(cfg_concurrency_, 0, 6);
        cfg_grid_->addWidget(cfg_public_, 0, 7);
        for (int c = 0; c < 8; ++c) cfg_grid_->setColumnStretch(c, c < 4 ? 3 : 1);
        kpi_grid_->addWidget(status_card_, 0, 0);
        kpi_grid_->addWidget(metrics_panel_, 0, 1);
        status_card_->setFixedWidth(340);
        for (int i = 0; i < 5; ++i) {
            set_role(kpi_values_[i], "compact", "false");
            kpi_hints_[i]->setVisible(true);
        }
    }

    if (small) {
        auto* tab0 = bottom_tabs_->widget(0);
        auto* tab1 = bottom_tabs_->widget(1);
        auto* l0 = qobject_cast<QVBoxLayout*>(tab0->layout());
        auto* l1 = qobject_cast<QVBoxLayout*>(tab1->layout());
        if (!l0) { l0 = new QVBoxLayout(tab0); l0->setContentsMargins(0, 0, 0, 0); }
        if (!l1) { l1 = new QVBoxLayout(tab1); l1->setContentsMargins(0, 0, 0, 0); }
        l0->addWidget(results_panel_);
        l1->addWidget(snapshot_panel_);
        bottom_wide_->setVisible(false);
        bottom_tabs_->setVisible(true);
    } else {
        bottom_wide_->addWidget(results_panel_);
        bottom_wide_->addWidget(snapshot_panel_);
        bottom_tabs_->setVisible(false);
        bottom_wide_->setVisible(true);
    }
    if (small) {
        if (pages_scroll_->widget() != pages_) pages_scroll_->setWidget(pages_);
        if (right_->indexOf(pages_scroll_) < 0) right_->addWidget(pages_scroll_, 1);
        right_->removeWidget(pages_);
    } else {
        if (pages_scroll_->widget() == pages_) pages_scroll_->takeWidget();
        right_->removeWidget(pages_scroll_);
        if (right_->indexOf(pages_) < 0) right_->addWidget(pages_, 1);
    }
    refresh_charts();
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
        if (token_) token_->cancel();
        primary_btn_->setText(QStringLiteral("取消中…"));
        set_role(primary_btn_, "role", "danger");
        set_status_text(QStringLiteral("正在取消"), QStringLiteral("等待在途探测结束"),
                        QStringLiteral("已完成的样本会保留"), QStringLiteral("取消中"), "pillWarn");
        return;
    }
    std::vector<core::ProbeJob> jobs;
    core::ProbeConfig cfg;
    QString error;
    if (!build_jobs(jobs, cfg, error)) {
        QMessageBox::warning(this, QStringLiteral("输入校验未通过"), error);
        return;
    }
    token_ = std::make_unique<core::CancellationToken>();
    running_ = true;
    run_ok_ = run_fail_ = 0;
    history_append_failures_ = 0;
    // One modal per application session; the inline notice keeps the running count without spam.
    if (history_warn_) history_warn_->setVisible(false);
    run_progress_.start(static_cast<int>(jobs.size()));
    run_started_at_ = core::Clock::now();
    set_config_enabled(false);
    primary_btn_->setText(QStringLiteral("取消诊断"));
    set_role(primary_btn_, "role", "danger");
    progress_->setRange(0, static_cast<int>(jobs.size()));
    progress_->setFormat(QStringLiteral("本轮 %v / %m · %p%"));
    progress_->setVisible(true);
    progress_->setValue(0);
    set_status_text(QStringLiteral("探测中"), QStringLiteral("准备发起 %1 个目标 × 路径任务").arg(jobs.size()),
                    QStringLiteral("显式路径 · 失败不回退 · 可随时取消"), QStringLiteral("进行中"), "pillInfo");
    refresh_charts();

    auto* raw_token = token_.get();
    const bool write_history = history_enabled_;
    worker_ = std::thread([this, jobs, cfg, raw_token, write_history]() {
        auto backend = platform::make_probe_backend_win32();
        core::Engine engine(*backend);
        engine.run(jobs, cfg, *raw_token, [this](const core::ProbeResult& r) {
            emit result_ready(QByteArray::fromStdString(storage::result_to_json(r).dump()));
        });
        emit probe_finished();
    });
    Q_UNUSED(write_history);
}

void MainWindow::cancel_probe_if_running() {
    if (running_ && token_) token_->cancel();
}

void MainWindow::set_config_enabled(bool enabled) {
    for (auto* w : std::vector<QWidget*>{
             target_edit_, url_edit_, http_proxy_edit_, socks5_proxy_edit_,
             timeout_spin_, icmp_samples_spin_, concurrency_spin_, public_check_,
             direct_chip_, http_chip_, socks_chip_, public_settings_check_,
             history_enabled_check_, clear_results_btn_}) {
        if (w) w->setEnabled(enabled);
    }
}

void MainWindow::on_result_ready(const QByteArray& json_line) {
    auto parsed = storage::Json::parse(json_line.toStdString());
    if (!parsed) return;
    auto decoded = storage::result_from_json(*parsed);
    if (!decoded.ok()) return;
    core::ProbeResult r = std::move(decoded.value());
    if (r.timestamp >= run_started_at_) {
        if (r.success) ++run_ok_;
        else if (r.error.code != core::ErrorCode::Cancelled) ++run_fail_;
    }
    session_.append(std::move(r));
    if (history_enabled_) {
        auto rec = history_store_->append(session_.results().back());
        if (!rec.ok()) {
            ++history_append_failures_;
            const QString reason = qs(rec.error().message);
            const QString msg = QStringLiteral("本地历史写入失败（%1 次）：%2；当前结果仍保留在会话中，可导出 CSV / JSON")
                .arg(history_append_failures_).arg(reason);
            if (history_warn_) {
                history_warn_->setText(msg);
                history_warn_->setToolTip(msg);
                history_warn_->setVisible(true);
            }
            if (!history_warning_shown_) {
                history_warning_shown_ = true;
                QMessageBox::warning(this, QStringLiteral("本地历史写入异常"), msg +
                    QStringLiteral("\n请检查数据目录权限。本轮采样不会丢失。"));
            }
        }
    }
    append_row(session_.results().back());
    run_progress_.on_result();
    progress_->setValue(run_progress_.completed);
    refresh_overview();
}

void MainWindow::on_finished() {
    running_ = false;
    if (worker_.joinable()) worker_.join();
    set_config_enabled(true);
    progress_->setVisible(false);
    primary_btn_->setText(QStringLiteral("开始诊断"));
    set_role(primary_btn_, "role", "primary");
    const bool cancelled = token_ && token_->is_cancelled();
    if (cancelled) {
        set_status_text(QStringLiteral("已取消"), QStringLiteral("本轮成功 %1 · 失败 %2 · 已保留全部完成样本").arg(run_ok_).arg(run_fail_),
                        QStringLiteral("取消不会伪造成功率；样本不足仍显示未知"), QStringLiteral("已取消"), "pillWarn");
    } else if (run_ok_ == 0) {
        set_status_text(QStringLiteral("诊断失败"), QStringLiteral("成功 0 · 失败 %1 · 检查错误类别与 raw_code").arg(run_fail_),
                        QStringLiteral("显式路径失败不会回退直连"), QStringLiteral("失败"), "pillErr");
    } else if (run_fail_ > 0) {
        set_status_text(QStringLiteral("部分成功"), QStringLiteral("成功 %1 · 失败 %2 · 查看详细结果与分组统计").arg(run_ok_).arg(run_fail_),
                        QStringLiteral("失败样本不计入 p50 / p95"), QStringLiteral("部分成功"), "pillWarn");
    } else {
        set_status_text(QStringLiteral("链路可达"), QStringLiteral("成功 %1 · 失败 0 · 已更新统计与趋势").arg(run_ok_),
                        QStringLiteral("实际路径见明细；直连不能绕过系统级 TUN"), QStringLiteral("完成"), "pillOk");
    }
    refresh_overview();
}

void MainWindow::append_row(const core::ProbeResult& r) {
    const int row = table_->rowCount();
    table_->insertRow(row);
    auto cell = [&](int col, const QString& text, const QString& role = {}) {
        auto* item = new QTableWidgetItem(text);
        item->setToolTip(text);
        if (!role.isEmpty()) item->setData(Qt::UserRole, role);
        table_->setItem(row, col, item);
    };
    cell(0, hms(r.timestamp));
    cell(1, qs(r.target_label));
    cell(2, qs(r.actual_path));
    int dns_ms = -1;
    for (const auto& st : r.stages) if (st.name == "dns" || st.name == "dns_proxy") { dns_ms = static_cast<int>(st.duration_ms); break; }
    cell(3, dns_ms >= 0 ? QString::number(dns_ms) : QStringLiteral("-"));
    cell(4, qs(r.icmp_interpretation).split(' ').first());
    cell(5, r.tcp_connect_ms ? QString::number(*r.tcp_connect_ms, 'f', 1) : QStringLiteral("-"));
    cell(6, r.http_status ? QString::number(*r.http_status) : QStringLiteral("-"));
    cell(7, r.http_ttfb_ms ? opt_ms(r.http_ttfb_ms) : QStringLiteral("-"));
    cell(8, r.success ? QStringLiteral("成功")
                      : QStringLiteral("%1 (%2)").arg(qs(error_code_name(r.error.code))).arg(r.error.raw_code),
         r.success ? QStringLiteral("ok") : QStringLiteral("err"));
    QString note = qs(r.icmp_interpretation);
    if (!r.error.message.empty()) note += QStringLiteral(" | ") + qs(r.error.message);
    cell(9, note.isEmpty() ? QStringLiteral("—") : note);
    if (row >= 200) table_->removeRow(0);
    table_->scrollToBottom();
}

void MainWindow::set_status_text(const QString& head, const QString& summary,
                                 const QString& foot, const QString& pill, const QString& pill_role) {
    status_head_->setText(head);
    status_summary_->setText(summary);
    status_foot_->setText(foot);
    status_pill_->setText(pill);
    set_role(status_pill_, "role", pill_role);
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
    const auto s = session_.summary(std::chrono::seconds(window_seconds_));
    const QString win = range_label(window_seconds_);
    if (s.samples == 0) {
        kpi_values_[0]->setText(QStringLiteral("未知"));
        kpi_hints_[0]->setText(QStringLiteral("0 / 0 成功 · ") + win);
    } else {
        kpi_values_[0]->setText(QString::number(s.success_rate.value() * 100.0, 'f', 1) + QStringLiteral("%"));
        kpi_hints_[0]->setText(QStringLiteral("%1 / %2 成功 · %3")
            .arg(s.successes).arg(s.samples).arg(win));
    }
    kpi_values_[1]->setText(opt_ms(s.p50_ms));
    const bool multiple_groups = session_.grouped_stats(std::chrono::seconds(window_seconds_)).size() > 1;
    kpi_hints_[1]->setText(multiple_groups ? QStringLiteral("多组数据，请查看路径对比")
                                          : QStringLiteral("成功样本 %1 条 · 实际延迟").arg(s.successes));
    kpi_values_[2]->setText(opt_ms(s.p95_ms));
    kpi_hints_[2]->setText(multiple_groups ? QStringLiteral("多组数据，请查看路径对比") : QStringLiteral("慢请求上界 · 需 ≥3 样本"));
    kpi_values_[3]->setText(opt_pct(s.loss_rate));
    kpi_hints_[3]->setText(multiple_groups ? QStringLiteral("多组数据，请查看路径对比") : QStringLiteral("ICMP 收发丢包统计"));
    kpi_values_[4]->setText(opt_ms(s.jitter_ms));
    kpi_hints_[4]->setText(multiple_groups ? QStringLiteral("多组数据，请查看路径对比") : QStringLiteral("相邻 ICMP RTT 波动"));
    status_summary_->setText(QStringLiteral("%1 个目标 · %2 条样本 · 窗口 %3")
        .arg(session_.target_ids().size()).arg(session_.results().size()).arg(win));
    status_foot_->setText(QStringLiteral("成功率分子/分母为实际成功/总样本 · 直连不能绕过系统级 TUN"));
}

void MainWindow::refresh_charts() {
    const auto labels = time_labels(std::chrono::seconds(window_seconds_));
    const auto win_txt = QStringLiteral("近 ") + range_label(window_seconds_) + QStringLiteral(" · ") + (show_p95_ ? QStringLiteral("p95") : QStringLiteral("p50"));
    auto update_combo = [this](QComboBox* combo) {
        const QString prev = combo->currentText();
        combo->blockSignals(true);
        combo->clear();
        for (const auto& id : session_.target_ids()) combo->addItem(qs(id));
        const int idx = combo->findText(prev);
        combo->setCurrentIndex(idx >= 0 ? idx : 0);
        combo->setToolTip(combo->currentText());
        combo->blockSignals(false);
    };
    update_combo(overview_target_);
    update_combo(compare_target_);

    auto fill = [&](TrendChart* chart, QComboBox* combo) {
        const std::string target = combo->currentText().toStdString();
        TrendChart::State state = TrendChart::State::Normal;
        QString message;
        if (running_) { state = TrendChart::State::Loading; message = QStringLiteral("探测中…实时按目标 × 路径 × 实际代理节点累计成功样本"); }
        else if (session_.results().empty()) { state = TrendChart::State::Empty; message = QStringLiteral("暂无样本 · 点击「开始诊断」生成首个结果"); }
        const auto chart_now = core::Clock::now();
        auto series = session_.chart_series(target, std::chrono::seconds(window_seconds_), chart_now);
        if (state == TrendChart::State::Normal && series.empty()) {
            state = TrendChart::State::Empty;
            message = QStringLiteral("该目标暂无 ≥3 条成功样本（失败不混入延迟）");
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
        chart->set_chart(QStringLiteral("延迟趋势（按路径分组）"), range_txt, x_labels,
                         std::move(series), show_p95_, state, message);
    };
    fill(overview_chart_, overview_target_);
    fill(compare_chart_, compare_target_);
}

void MainWindow::refresh_group_cards() {
    if (!compare_cards_area_) return;
    auto* holder = new QWidget(compare_cards_area_);
    auto* lay = new QVBoxLayout(holder);
    lay->setContentsMargins(2, 2, 2, 2);
    lay->setSpacing(9);
    const auto groups = session_.grouped_stats(std::chrono::seconds(window_seconds_));
    if (groups.empty()) {
        lay->addWidget(label(QStringLiteral("暂无分组统计 · 先运行一次诊断"), "cap", holder));
        lay->addStretch(1);
        compare_cards_area_->setWidget(holder);
        return;
    }
    const auto& t = tokens(dark_theme_);
    for (const auto& g : groups) {
        auto* card = card_frame(holder);
        auto* cl = new QVBoxLayout(card);
        cl->setContentsMargins(12, 10, 12, 10);
        cl->setSpacing(7);
        auto* head = new QHBoxLayout();
        auto* target_lb = label(qs(g.target_id), "cardTitle", card);
        set_elided(target_lb, qs(g.target_id));
        head->addWidget(target_lb);
        const QString pname = qs(core::path_kind_name(g.path));
        const char* pill_role = (g.path == core::ProbePathKind::Direct) ? "pillInfo"
                              : (g.path == core::ProbePathKind::HttpProxy) ? "pillWarn" : "pillOk";
        auto* pill = label(pname, pill_role, card);
        head->addWidget(pill);
        if (!g.actual_path.empty()) {
            auto* ep = label({}, "muted", card);
            set_elided(ep, qs(g.actual_path));
            ep->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
            head->addWidget(ep, 1);
        }
        head->addStretch(1);
        head->addWidget(label(QStringLiteral("%1 / %2 成功 · 近 %3")
            .arg(g.successes).arg(g.samples).arg(range_label(window_seconds_)), "muted", card));
        cl->addLayout(head);

        auto* row = new QHBoxLayout();
        row->setSpacing(6);
        const QStringList vals = {
            QString::number(g.success_rate * 100.0, 'f', 1) + QStringLiteral("%"),
            opt_ms(g.p50_ms), opt_ms(g.p95_ms), opt_pct(g.loss_rate), opt_ms(g.jitter_ms)
        };
        const QStringList keys = {QStringLiteral("成功率"), QStringLiteral("p50"), QStringLiteral("p95"),
                                  QStringLiteral("丢包"), QStringLiteral("抖动")};
        for (int i = 0; i < 5; ++i) {
            auto* cell = new QWidget(card);
            cell->setObjectName("subtleBox");
            auto* ul = new QVBoxLayout(cell);
            ul->setContentsMargins(9, 7, 9, 7);
            ul->setSpacing(2);
            ul->addWidget(label(keys[i], "kpiLabel", cell));
            ul->addWidget(label(vals[i], "cardTitle", cell));
            row->addWidget(cell, 1);
        }
        cl->addLayout(row);
        if (!g.error_counts.empty()) {
            QStringList errs;
            for (const auto& [k, v] : g.error_counts) errs << QStringLiteral("%1 × %2").arg(qs(k)).arg(v);
            auto* err_lb = label(QStringLiteral("错误分布：") + errs.join(QStringLiteral(" · ")), "muted", card);
            err_lb->setStyleSheet(QStringLiteral("color:%1;").arg(color_hex(t.err)));
            cl->addWidget(err_lb);
        }
        lay->addWidget(card);
    }
    lay->addStretch(1);
    compare_cards_area_->setWidget(holder);
}

void MainWindow::refresh_overview() {
    refresh_kpi();
    refresh_charts();
    if (pages_ && pages_->currentIndex() == 1) refresh_group_cards();
}

void MainWindow::refresh_snapshot() {
    core::CancellationToken token;
    auto backend = platform::make_probe_backend_win32();
    auto snap = backend->snapshot(token);
    if (snap.ok()) {
        snapshot_ = std::move(snap.value());
        snapshot_valid_ = true;
    } else {
        snapshot_valid_ = false;
    }
    if (compact_snapshot_area_) {
        compact_snapshot_area_->setWidget(snapshot_valid_
            ? build_snapshot_compact(snapshot_, dark_theme_, compact_snapshot_area_)
            : label(qs(snap.error().message), "muted", compact_snapshot_area_));
    }
    if (snapshot_detail_area_) {
        snapshot_detail_area_->setWidget(snapshot_valid_
            ? build_snapshot_detail(snapshot_, dark_theme_, snapshot_detail_area_)
            : label(qs(snap.error().message), "muted", snapshot_detail_area_));
    }
}

void MainWindow::copy_snapshot() {
    if (!snapshot_valid_) { refresh_snapshot(); }
    if (!snapshot_valid_) { QMessageBox::warning(this, QStringLiteral("快照失败"), QStringLiteral("无法读取系统快照")); return; }
    QApplication::clipboard()->setText(snapshot_plain_summary(snapshot_));
}

void MainWindow::clear_results() {
    session_.clear();
    table_->setRowCount(0);
    refresh_overview();
    set_status_text(QStringLiteral("等待诊断"), QStringLiteral("会话结果已清空 · 本地历史不受影响"),
                    QStringLiteral("实际路径：直连不能绕过系统级 TUN"), QStringLiteral("就绪"), "pillInfo");
}

void MainWindow::export_csv() {
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出 CSV"), {}, QStringLiteral("CSV (*.csv)"));
    if (path.isEmpty()) return;
    auto res = storage::export_csv(session_.results(), path.toStdString());
    if (!res.ok()) QMessageBox::warning(this, QStringLiteral("导出失败"), qs(res.error().message));
}

void MainWindow::export_json() {
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出 JSON"), {}, QStringLiteral("JSON (*.json)"));
    if (path.isEmpty()) return;
    auto res = storage::export_json(session_.results(), path.toStdString());
    if (!res.ok()) QMessageBox::warning(this, QStringLiteral("导出失败"), qs(res.error().message));
}

void MainWindow::refresh_history() {
    history_results_ = history_store_->load(24h * 365);
    if (history_count_) history_count_->setText(QStringLiteral("%1 条").arg(history_results_.size()));
    if (!history_table_) return;
    history_table_->setRowCount(0);
    const auto recent = history_results_.size() > 300
        ? std::vector<core::ProbeResult>(history_results_.end() - 300, history_results_.end())
        : history_results_;
    for (const auto& r : recent) {
        const int row = history_table_->rowCount();
        history_table_->insertRow(row);
        QStringList vals = {hms(r.timestamp), qs(r.target_label), qs(r.actual_path),
            r.success ? QStringLiteral("成功") : qs(error_code_name(r.error.code)),
            r.http_status ? QString::number(*r.http_status) : QStringLiteral("-"),
            qs(r.error.message).isEmpty() ? QStringLiteral("—") : qs(r.error.message)};
        for (int c = 0; c < vals.size(); ++c) {
            auto* item = new QTableWidgetItem(vals[c]);
            item->setToolTip(vals[c]);
            history_table_->setItem(row, c, item);
        }
    }
}

void MainWindow::export_history_csv() {
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出历史 CSV"), {}, QStringLiteral("CSV (*.csv)"));
    if (path.isEmpty()) return;
    auto res = storage::export_csv(history_results_, path.toStdString());
    if (!res.ok()) QMessageBox::warning(this, QStringLiteral("导出失败"), qs(res.error().message));
}

void MainWindow::export_history_json() {
    const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("导出历史 JSON"), {}, QStringLiteral("JSON (*.json)"));
    if (path.isEmpty()) return;
    auto res = storage::export_json(history_results_, path.toStdString());
    if (!res.ok()) QMessageBox::warning(this, QStringLiteral("导出失败"), qs(res.error().message));
}

void MainWindow::clear_local_history() {
    if (QMessageBox::question(this, QStringLiteral("确认清空"),
            QStringLiteral("仅删除本地历史文件 history.jsonl？此操作不可撤销，会话内结果不受影响。")) != QMessageBox::Yes) return;
    std::error_code ec;
    const auto file = history_store_->data_dir() / "history.jsonl";
    std::filesystem::remove(file, ec);
    refresh_history();
}

} // namespace netscope::gui
