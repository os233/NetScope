#include "MainWindow.hpp"
#include "HistoryStore.hpp"
#include "Motion.hpp"
#include "Widgets.hpp"
#include <QButtonGroup>
#include <QComboBox>
#include <QDir>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QStyleOptionSpinBox>
#include <QTabWidget>
#include <QVBoxLayout>

namespace netscope::gui {
namespace {

class TargetPicker final : public QComboBox {
public:
    using QComboBox::QComboBox;
protected:
    void paintEvent(QPaintEvent* event) override {
        QComboBox::paintEvent(event);
        QPainter p(this);
        draw_symbol(p, QRect(width() - 22, (height() - 14) / 2, 14, 14), Glyph::Down, current_theme().muted);
    }
};

class StepField final : public QSpinBox {
public:
    using QSpinBox::QSpinBox;
protected:
    void paintEvent(QPaintEvent* event) override {
        QSpinBox::paintEvent(event);
        QStyleOptionSpinBox opt;
        initStyleOption(&opt);
        QPainter p(this);
        for (const auto part : {QStyle::SC_SpinBoxUp, QStyle::SC_SpinBoxDown}) {
            const auto center = style()->subControlRect(QStyle::CC_SpinBox, &opt, part, this).center();
            p.save();
            p.translate(center);
            if (part == QStyle::SC_SpinBoxUp) p.rotate(180);
            draw_symbol(p, QRectF(-6, -6, 12, 12), Glyph::Down, current_theme().text2);
            p.restore();
        }
    }
};

QWidget* field(QWidget* parent, const QString& name, QWidget* control) {
    auto* box = new QWidget(parent);
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);
    auto* caption = label(name, "kpiLabel", box);
    caption->setBuddy(control);
    control->setAccessibleName(name);
    layout->addWidget(caption);
    layout->addWidget(control);
    return box;
}

QVBoxLayout* panel_layout(QWidget* panel, int padding = 17, int gap = 12) {
    auto* lay = new QVBoxLayout(panel);
    lay->setContentsMargins(padding, padding, padding, padding);
    lay->setSpacing(gap);
    return lay;
}

QVBoxLayout* page_layout(QWidget* page) {
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(20, 2, 20, 20);
    layout->setSpacing(14);
    return layout;
}

QFrame* segment(QWidget* parent, QBoxLayout*& buttons) {
    auto* frame = card_frame(parent, "segmented");
    buttons = new QHBoxLayout(frame);
    buttons->setContentsMargins(3, 3, 3, 3);
    buttons->setSpacing(2);
    return frame;
}

// Accessible toggle actions can change the selection without emitting clicked().
void on_selected(QButtonGroup* group, QObject* context, auto apply) {
    QObject::connect(group, &QButtonGroup::idToggled, context, [apply](int id, bool checked) {
        if (checked) apply(id);
    });
}

void divider(QBoxLayout* layout) {
    auto* line = card_frame(layout->parentWidget(), "divider");
    if (layout->direction() == QBoxLayout::TopToBottom) line->setFixedHeight(1);
    else line->setFixedWidth(1);
    layout->addWidget(line);
}

} // namespace

void MainWindow::build_ui() {
    central_ = new QWidget(this);
    central_->setObjectName("central");
    auto* root = new QHBoxLayout(central_);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    side_ = card_frame(central_, "side");
    auto* rail = new QVBoxLayout(side_);
    rail->setContentsMargins(13, 21, 13, 16);
    rail->setSpacing(5);
    auto* brand = new QHBoxLayout;
    brand->setContentsMargins(9, 0, 0, 0);
    brand->setSpacing(10);
    brand->addWidget(badge(side_, Glyph::Brand, 38));
    brand->addWidget(label(QStringLiteral("NetScope"), "brand", side_));
    brand->addStretch();
    rail->addLayout(brand);
    rail->addSpacing(26);
    auto* section = label(QStringLiteral("工作台"), "overline", side_);
    section->setContentsMargins(16, 0, 0, 6);
    rail->addWidget(section);
    auto* navigation = new QButtonGroup(this);
    const QStringList names{"总览", "路径对比", "系统快照", "历史记录", "设置与隐私"};
    constexpr Glyph icons[]{Glyph::Overview, Glyph::Compare, Glyph::Snapshot, Glyph::History, Glyph::Settings};
    for (int i = 0; i < 5; ++i) {
        if (i == 4) {
            rail->addSpacing(10);
            divider(rail);
            rail->addSpacing(10);
        }
        auto* button = action(side_, names[i], icons[i], "nav");
        nav_buttons_[i] = button;
        button->setObjectName(QStringLiteral("nav%1").arg(i));
        button->setAccessibleName(names[i]);
        button->setToolTip(names[i]);
        button->setCheckable(true);
        navigation->addButton(button, i);
        rail->addWidget(button);
    }
    on_selected(navigation, this, [this](int index) { select_view(index); });
    rail->addStretch(1);
    auto* local = new QWidget(side_);
    local->setObjectName("localNotice");
    auto* privacy = new QHBoxLayout(local);
    privacy->setContentsMargins(8, 0, 0, 12);
    privacy->setSpacing(9);
    privacy->addWidget(badge(local, Glyph::Shield, 29, Ink::Success));
    auto* note = new QVBoxLayout;
    note->setSpacing(3);
    note->addWidget(label(QStringLiteral("只读诊断"), "strong", local));
    note->addWidget(label(QStringLiteral("数据仅保存在本机"), "cap", local));
    privacy->addLayout(note, 1);
    rail->addWidget(local);
    auto* mode = segment(side_, theme_row_);
    light_btn_ = action(mode, QStringLiteral("浅色"), Glyph::Light, "seg");
    dark_btn_ = action(mode, QStringLiteral("深色"), Glyph::Dark, "seg");
    light_btn_->setObjectName("lightTheme");
    dark_btn_->setObjectName("darkTheme");
    auto* sidebar_modes = new QButtonGroup(mode);
    for (auto* button : {light_btn_, dark_btn_}) {
        button->setCheckable(true);
        sidebar_modes->addButton(button, button == dark_btn_ ? 1 : 0);
        button->setAccessibleName(button->text());
        button->setToolTip(button->text() + QStringLiteral("主题"));
        button->setMinimumHeight(23);
        theme_row_->addWidget(button, 1);
    }
    rail->addWidget(mode);

    auto* content = new QVBoxLayout;
    content->setContentsMargins(0, 0, 0, 0);
    content->setSpacing(0);
    header_ = new QWidget(central_);
    auto* top = new QHBoxLayout(header_);
    top->setContentsMargins(23, 0, 21, 0);
    top->setSpacing(10);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(3);
    titles->addStretch();
    page_title_ = label({}, "title", header_);
    page_title_->setObjectName("pageTitle");
    page_sub_ = elided({}, "sub", header_);
    titles->addWidget(page_title_);
    titles->addWidget(page_sub_);
    titles->addStretch();
    top->addLayout(titles, 1);
    island_ = new ActivityIsland(header_);
    island_->setFixedWidth(224);
    top->addWidget(island_);
    auto* actions = new QHBoxLayout;
    actions->setSpacing(10);
    actions->addStretch();
    export_btn_ = action(header_, QStringLiteral("导出会话"), Glyph::Export);
    export_btn_->setObjectName("export");
    export_btn_->setMinimumHeight(24);
    auto* export_menu = new QMenu(export_btn_);
    export_menu->addAction(QStringLiteral("导出 CSV"), this, [this] {
        if (pages_->currentIndex() == 3) export_history_csv();
        else export_csv();
    });
    export_menu->addAction(QStringLiteral("导出 JSON"), this, [this] {
        if (pages_->currentIndex() == 3) export_history_json();
        else export_json();
    });
    export_btn_->setMenu(export_menu);
    primary_btn_ = action(header_, QStringLiteral("开始诊断"), Glyph::Play, "primary", Ink::Primary);
    primary_btn_->setObjectName("run");
    primary_btn_->setMinimumWidth(123);
    actions->addWidget(export_btn_);
    actions->addWidget(primary_btn_);
    top->addLayout(actions, 1);
    content->addWidget(header_);

    pages_ = new QStackedWidget(central_);
    pages_->setObjectName("pages");
    pages_->addWidget(build_overview());
    pages_->addWidget(build_compare());
    pages_->addWidget(build_snapshot_view());
    pages_->addWidget(build_history_view());
    pages_->addWidget(build_settings_view());
    content->addWidget(pages_, 1);
    root->addWidget(side_);
    root->addLayout(content, 1);
    setCentralWidget(central_);
    transition_ = new TransitionLayer(central_);
    connect(primary_btn_, &QPushButton::clicked, this, &MainWindow::start_or_cancel);
    on_selected(sidebar_modes, this, [this](int id) { set_dark_theme(id == 1); });

    for (auto* target : {overview_target_, compare_target_}) {
        connect(target, &QComboBox::currentTextChanged, this, [this, target](const QString& id) {
            auto* other = target == overview_target_ ? compare_target_ : overview_target_;
            const QSignalBlocker blocker(other);
            other->setCurrentText(id);
            refresh_charts();
            if (pages_->currentIndex() == 1) refresh_group_cards();
        });
    }
}

QWidget* MainWindow::build_config(QWidget* parent) {
    auto* cfg = card_frame(parent, "configBar");
    auto* column = panel_layout(cfg, 15, 13);
    auto* row = new QHBoxLayout;
    row->setSpacing(14);
    target_edit_ = new QLineEdit(QStringLiteral("127.0.0.1:8080"), cfg);
    target_edit_->setObjectName("target");
    target_edit_->setPlaceholderText(QStringLiteral("IP 地址或主机名"));
    target_edit_->setToolTip(QStringLiteral("支持 HOST:PORT，多个目标用逗号或空格分隔。默认只接受本机和私网 IP。"));
    target_edit_->setClearButtonEnabled(true);
    row->addWidget(field(cfg, QStringLiteral("诊断目标"), target_edit_), 4);
    url_edit_ = new QLineEdit(cfg);
    url_edit_->setObjectName("url");
    url_edit_->setPlaceholderText(QStringLiteral("留空自动推导"));
    url_edit_->setToolTip(QStringLiteral("可指定同主机的 HTTP 或 HTTPS 地址，多条 URL 用空格分隔。"));
    row->addWidget(field(cfg, QStringLiteral("HTTP(S) URL"), url_edit_), 4);

    auto* routes = new QWidget(cfg);
    auto* paths = new QHBoxLayout(routes);
    paths->setContentsMargins(0, 0, 0, 0);
    paths->setSpacing(6);
    direct_chip_ = new ActionButton(QStringLiteral("直连"), routes, "chip");
    http_chip_ = new ActionButton(QStringLiteral("HTTP"), routes, "chip");
    socks_chip_ = new ActionButton(QStringLiteral("SOCKS5"), routes, "chip");
    direct_chip_->setObjectName("direct");
    http_chip_->setObjectName("http");
    socks_chip_->setObjectName("socks");
    direct_chip_->setToolTip(QStringLiteral("直连不会绕过系统路由或 TUN"));
    http_chip_->setToolTip(QStringLiteral("选中后填写 HTTP 代理，不会自动回退至直连"));
    socks_chip_->setToolTip(QStringLiteral("选中后填写 SOCKS5 代理，不会自动回退至直连"));
    for (auto* button : {direct_chip_, http_chip_, socks_chip_}) {
        button->setCheckable(true);
        paths->addWidget(button);
    }
    direct_chip_->setChecked(true);
    row->addWidget(field(cfg, QStringLiteral("诊断路径 · 可多选"), routes));
    advanced_ = action(cfg, QStringLiteral("更多配置"), Glyph::Sliders);
    advanced_->setObjectName("advanced");
    advanced_->setCheckable(true);
    auto* more = new QVBoxLayout;
    more->setSpacing(6);
    scope_hint_ = label({}, "cap", cfg);
    scope_hint_->setAlignment(Qt::AlignCenter);
    more->addWidget(scope_hint_);
    more->addWidget(advanced_);
    row->addLayout(more);
    column->addLayout(row);

    proxy_fields_ = new RevealPanel(cfg);
    auto* proxy = new QHBoxLayout(proxy_fields_);
    proxy->setContentsMargins(0, 0, 0, 0);
    proxy->setSpacing(14);
    http_proxy_edit_ = new QLineEdit(proxy_fields_);
    http_proxy_edit_->setObjectName("httpEndpoint");
    http_proxy_edit_->setPlaceholderText(QStringLiteral("http://host:port"));
    socks5_proxy_edit_ = new QLineEdit(proxy_fields_);
    socks5_proxy_edit_->setObjectName("socksEndpoint");
    socks5_proxy_edit_->setPlaceholderText(QStringLiteral("socks5://host:port"));
    proxy->addWidget(field(proxy_fields_, QStringLiteral("HTTP 代理地址"), http_proxy_edit_), 1);
    proxy->addWidget(field(proxy_fields_, QStringLiteral("SOCKS5 代理地址"), socks5_proxy_edit_), 1);
    column->addWidget(proxy_fields_);

    options_ = new RevealPanel(cfg);
    auto* options = new QHBoxLayout(options_);
    options->setContentsMargins(0, 0, 0, 0);
    options->setSpacing(13);
    timeout_spin_ = new StepField(options_);
    timeout_spin_->setObjectName("timeout");
    timeout_spin_->setRange(200, 60000);
    timeout_spin_->setValue(3000);
    timeout_spin_->setSuffix(QStringLiteral(" ms"));
    icmp_samples_spin_ = new StepField(options_);
    icmp_samples_spin_->setObjectName("icmp");
    icmp_samples_spin_->setRange(1, 20);
    icmp_samples_spin_->setValue(3);
    icmp_samples_spin_->setSuffix(QStringLiteral(" 次"));
    concurrency_spin_ = new StepField(options_);
    concurrency_spin_->setRange(1, 16);
    concurrency_spin_->setValue(4);
    options->addWidget(field(options_, QStringLiteral("超时时间"), timeout_spin_), 2);
    options->addWidget(field(options_, QStringLiteral("ICMP 样本"), icmp_samples_spin_), 2);
    options->addWidget(field(options_, QStringLiteral("并发数"), concurrency_spin_), 2);
    public_check_ = new Switch(QStringLiteral("允许公网（低频）"), options_);
    public_check_->setObjectName("public");
    options->addWidget(public_check_, 0, Qt::AlignBottom);
    column->addWidget(options_);
    for (auto* toggle : {advanced_, http_chip_, socks_chip_})
        connect(toggle, &QPushButton::toggled, this, &MainWindow::update_config);
    connect(public_check_, &QCheckBox::toggled, this, &MainWindow::update_config);
    connect(http_proxy_edit_, &QLineEdit::textChanged, this, [this](const QString& s) {
        if (!s.trimmed().isEmpty()) http_chip_->setChecked(true);
    });
    connect(socks5_proxy_edit_, &QLineEdit::textChanged, this, [this](const QString& s) {
        if (!s.trimmed().isEmpty()) socks_chip_->setChecked(true);
    });
    update_config();
    return cfg;
}

void MainWindow::update_config() {
    const bool more = advanced_->isChecked();
    options_->reveal(more);
    advanced_->setText(more ? QStringLiteral("收起配置") : QStringLiteral("更多配置"));
    http_proxy_edit_->parentWidget()->setVisible(more || http_chip_->isChecked());
    socks5_proxy_edit_->parentWidget()->setVisible(more || socks_chip_->isChecked());
    proxy_fields_->reveal(more || http_chip_->isChecked() || socks_chip_->isChecked());
    const bool public_net = public_check_->isChecked();
    scope_hint_->setText(public_net ? QStringLiteral("已允许公网") : QStringLiteral("仅本机与私网"));
    set_style_property(scope_hint_, "role", public_net ? "error" : "cap");
}

QWidget* MainWindow::build_metrics(QWidget* parent) {
    auto* zone = new QWidget(parent);
    auto* row = new QHBoxLayout(zone);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(14);
    status_card_ = new SignalCard(zone);
    status_card_->setObjectName("runSummary");
    auto* status = panel_layout(status_card_, 16, 4);
    auto* title = new QHBoxLayout;
    title->setSpacing(9);
    status_head_ = label({}, "statusHead", status_card_);
    status_head_->setObjectName("statusHeading");
    status_pill_ = label({}, "onBlue", status_card_);
    title->addWidget(status_head_);
    title->addWidget(status_pill_, 0, Qt::AlignVCenter);
    title->addStretch();
    status->addLayout(title);
    status_summary_ = elided({}, "statusLine", status_card_);
    status_summary_->setObjectName("statusSummary");
    status_foot_ = elided({}, "statusMeta", status_card_);
    status->addWidget(status_summary_);
    status->addWidget(status_foot_);
    row->addWidget(status_card_, 1);

    auto* metrics = card_frame(zone, "metricPanel");
    auto* values = new QHBoxLayout(metrics);
    values->setContentsMargins(6, 13, 6, 13);
    values->setSpacing(1);
    latency_panel_ = new QStackedWidget(metrics);
    auto* single = new QWidget(latency_panel_);
    auto* breakdown = new QHBoxLayout(single);
    breakdown->setContentsMargins(0, 0, 0, 0);
    breakdown->setSpacing(1);
    latency_panel_->addWidget(single);
    const QStringList names{"成功率", "延迟 p50", "延迟 p95", "丢包率", "抖动"};
    constexpr Glyph icons[]{Glyph::Check, Glyph::Time, Glyph::Timer, Glyph::Loss, Glyph::Jitter};
    for (int i = 0; i < 5; ++i) {
        auto* strip = i == 0 ? values : breakdown;
        auto* owner = strip->parentWidget();
        if (i > 1) divider(strip);
        auto* cell = new QVBoxLayout;
        cell->setSpacing(3);
        cell->setContentsMargins(10, 1, 3, 1);
        auto* caption = new QHBoxLayout;
        caption->setSpacing(5);
        caption->addWidget(badge(owner, icons[i], 16, i == 0 ? Ink::Success : Ink::Accent));
        caption->addWidget(label(names[i], "kpiLabel", owner));
        caption->addStretch();
        cell->addLayout(caption);
        kpi_values_[i] = label({}, "kpiValue", owner);
        kpi_values_[i]->setObjectName(QStringLiteral("kpi%1").arg(i));
        kpi_values_[i]->setMinimumHeight(32);
        kpi_values_[i]->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        cell->addWidget(kpi_values_[i], 1);
        kpi_hints_[i] = elided({}, "kpiHint", owner);
        cell->addWidget(kpi_hints_[i]);
        strip->addLayout(cell, 1);
    }
    auto* multiple = new QWidget(latency_panel_);
    auto* summary = new QHBoxLayout(multiple);
    summary->setContentsMargins(16, 0, 10, 0);
    summary->setSpacing(12);
    summary->addWidget(badge(multiple, Glyph::Route, 38));
    auto* notes = new QVBoxLayout;
    notes->setSpacing(5);
    notes->addStretch();
    grouping_caption_ = label({}, "strong", multiple);
    notes->addWidget(grouping_caption_);
    notes->addWidget(elided(QStringLiteral("各组分别计算延迟、丢包率和抖动。"), "muted", multiple));
    notes->addStretch();
    summary->addLayout(notes, 1);
    auto* compare = action(multiple, QStringLiteral("查看路径对比"), Glyph::Forward, "ghost", Ink::Accent);
    compare->setLayoutDirection(Qt::RightToLeft);
    compare->setObjectName("openComparison");
    connect(compare, &QPushButton::clicked, this, [this] { select_view(1); });
    summary->addWidget(compare);
    latency_panel_->addWidget(multiple);
    divider(values);
    values->addWidget(latency_panel_, 4);
    row->addWidget(metrics, 3);
    return zone;
}

QWidget* MainWindow::build_chart(QWidget* parent, bool compare) {
    const int page_id = compare ? 1 : 0;
    auto* card = card_frame(parent);
    auto* chart = panel_layout(card, 16, 8);
    auto* head = heading(card, Glyph::Activity, compare ? QStringLiteral("路径延迟") : QStringLiteral("延迟趋势"));
    auto* targets = new TargetPicker(card);
    targets->setObjectName(compare ? "compareTarget" : "overviewTarget");
    targets->setAccessibleName(QStringLiteral("趋势图目标"));
    targets->setPlaceholderText(QStringLiteral("暂无目标"));
    targets->setMinimumContentsLength(10);
    targets->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    targets->setMaximumWidth(225);
    head->addWidget(targets, 1);
    head->addStretch(1);
    auto add_group = [&](const QList<QPair<int, QString>>& choices) {
        auto* group = new QButtonGroup(card);
        QBoxLayout* buttons = nullptr;
        auto* container = segment(card, buttons);
        for (const auto& [id, name] : choices) {
            auto* button = new ActionButton(name, container, "seg");
            button->setCheckable(true);
            group->addButton(button, id);
            buttons->addWidget(button);
        }
        group->button(choices.first().first)->setChecked(true);
        head->addWidget(container);
        return group;
    };
    auto* windows = add_group({{300, "5 分钟"}, {900, "15 分钟"}, {3600, "1 小时"}});
    auto* metrics = add_group({{0, "p50"}, {1, "p95"}});
    window_groups_[page_id] = windows;
    metric_groups_[page_id] = metrics;
    on_selected(windows, this, [this](int seconds) { set_window_seconds(seconds); });
    on_selected(metrics, this, [this](int id) { set_show_p95(id == 1); });
    chart->addLayout(head);
    auto* plot = new TrendChart(card);
    plot->setObjectName(compare ? "compareChart" : "overviewChart");
    plot->setAccessibleName(QStringLiteral("按目标和路径分组的延迟趋势"));
    chart->addWidget(plot, 1);
    if (compare) {
        compare_chart_ = plot;
        compare_target_ = targets;
    } else {
        overview_chart_ = plot;
        overview_target_ = targets;
    }
    return card;
}

void MainWindow::build_results(QWidget* page) {
    auto* layout = qobject_cast<QVBoxLayout*>(page->layout());
    bottom_wide_ = new QSplitter(Qt::Horizontal, page);
    bottom_wide_->setObjectName("wideResults");
    bottom_wide_->setHandleWidth(14);
    bottom_wide_->setChildrenCollapsible(false);
    results_panel_ = card_frame(bottom_wide_);
    auto* results = panel_layout(results_panel_, 15, 9);
    auto* row = heading(results_panel_, Glyph::Server, QStringLiteral("详细结果"));
    result_count_ = label({}, "pillNeutral", results_panel_);
    row->addWidget(result_count_, 0, Qt::AlignVCenter);
    row->addStretch();
    clear_results_btn_ = action(results_panel_, QStringLiteral("清空结果"), Glyph::Trash, "ghost", Ink::Subtle);
    clear_results_btn_->setObjectName("clearResults");
    clear_results_btn_->setToolTip(QStringLiteral("仅清空本次会话，不删除本地历史记录"));
    connect(clear_results_btn_, &QPushButton::clicked, this, &MainWindow::clear_results);
    row->addWidget(clear_results_btn_);
    results->addLayout(row);
    table_ = new ResultTable(results_panel_, false);
    results->addWidget(table_, 1);

    snapshot_panel_ = card_frame(bottom_wide_);
    snapshot_panel_->setMinimumWidth(275);
    auto* summary = panel_layout(snapshot_panel_, 15, 9);
    auto* title = heading(snapshot_panel_, Glyph::Snapshot, QStringLiteral("系统快照"));
    title->addStretch();
    auto* full = action(snapshot_panel_, QStringLiteral("查看全部"), Glyph::Forward, "ghost", Ink::Accent);
    full->setLayoutDirection(Qt::RightToLeft);
    connect(full, &QPushButton::clicked, this, [this] { select_view(2); });
    title->addWidget(full);
    summary->addLayout(title);
    compact_snapshot_area_ = scroll_area(snapshot_panel_, "snapshotSummary");
    summary->addWidget(compact_snapshot_area_, 1);
    bottom_wide_->addWidget(results_panel_);
    bottom_wide_->addWidget(snapshot_panel_);
    bottom_wide_->setSizes({840, 360});
    layout->addWidget(bottom_wide_, 4);
    bottom_tabs_ = new QTabWidget(page);
    bottom_tabs_->setObjectName("compactResults");
    bottom_tabs_->hide();
    layout->addWidget(bottom_tabs_, 4);
}

QWidget* MainWindow::build_overview() {
    auto* area = scroll_area(pages_, "overviewScroll");
    auto* page = new QWidget;
    auto* layout = page_layout(page);
    layout->addWidget(build_config(page));
    history_warn_ = paragraph({}, "pillErr", page);
    history_warn_->setObjectName("historyWarning");
    history_warn_->hide();
    layout->addWidget(history_warn_);
    layout->addWidget(build_metrics(page));
    layout->addWidget(build_chart(page, false), 5);
    build_results(page);
    area->setWidget(page);
    page->setAutoFillBackground(false);
    return area;
}

QWidget* MainWindow::build_compare() {
    auto* page = new QWidget(pages_);
    auto* layout = page_layout(page);
    layout->addWidget(build_chart(page, true), 4);
    auto* head = heading(page, Glyph::Route, QStringLiteral("路径明细"));
    group_count_ = label({}, "pillNeutral", page);
    head->addWidget(group_count_);
    head->addStretch();
    head->addWidget(label(QStringLiteral("按实际节点分别统计，失败不计入延迟"), "muted", page));
    layout->addLayout(head);
    compare_cards_area_ = scroll_area(page, "groups");
    compare_cards_area_->setMinimumHeight(142);
    layout->addWidget(compare_cards_area_, 6);
    return page;
}

QWidget* MainWindow::build_snapshot_view() {
    auto* page = new QWidget(pages_);
    auto* layout = page_layout(page);
    auto* top = card_frame(page, "hint");
    auto* bar = new QHBoxLayout(top);
    bar->setContentsMargins(16, 11, 13, 11);
    bar->setSpacing(10);
    bar->addWidget(badge(top, Glyph::Shield, 21));
    bar->addWidget(label(QStringLiteral("已脱敏"), "accent", top));
    snapshot_time_ = elided({}, "body", top);
    bar->addWidget(snapshot_time_, 1);
    auto* refresh = action(top, QStringLiteral("刷新快照"), Glyph::Refresh);
    auto* copy = action(top, QStringLiteral("复制脱敏摘要"), Glyph::Copy);
    refresh->setObjectName("refreshSnapshot");
    copy->setObjectName("copySnapshot");
    connect(refresh, &QPushButton::clicked, this, [this] {
        snapshot_notify_ = true;
        refresh_snapshot();
    });
    connect(copy, &QPushButton::clicked, this, &MainWindow::copy_snapshot);
    bar->addWidget(refresh);
    bar->addWidget(copy);
    layout->addWidget(top);
    snapshot_detail_area_ = scroll_area(page, "snapshotDetail");
    layout->addWidget(snapshot_detail_area_, 1);
    return page;
}

QWidget* MainWindow::build_history_view() {
    auto* page = new QWidget(pages_);
    auto* layout = page_layout(page);
    auto* card = card_frame(page);
    auto* body = panel_layout(card);
    auto* top = heading(card, Glyph::History, QStringLiteral("本地记录"));
    history_count_ = label({}, "pillNeutral", card);
    history_count_->setObjectName("historyCount");
    top->addWidget(history_count_);
    top->addStretch();
    history_search_ = new QLineEdit(card);
    history_search_->setObjectName("historySearch");
    history_search_->setAccessibleName(QStringLiteral("筛选历史记录"));
    history_search_->setPlaceholderText(QStringLiteral("搜索目标、路径或结果"));
    history_search_->setClearButtonEnabled(true);
    history_search_->addAction(symbol(Glyph::Search, Ink::Subtle), QLineEdit::LeadingPosition);
    history_search_->setMinimumWidth(210);
    auto* reload = action(card, QStringLiteral("刷新"), Glyph::Refresh);
    reload->setObjectName("reloadHistory");
    connect(reload, &QPushButton::clicked, this, [this] { load_history(true); });
    connect(history_search_, &QLineEdit::textChanged, this, &MainWindow::filter_history);
    top->addWidget(history_search_);
    top->addWidget(reload);
    body->addLayout(top);
    history_table_ = new ResultTable(card, true);
    body->addWidget(history_table_, 1);
    body->addWidget(paragraph(QStringLiteral("列表和搜索仅显示最近 300 条。导出包含近 365 天的全部本地记录，不受搜索影响。"), "muted", card));
    layout->addWidget(card, 1);
    return page;
}

QWidget* MainWindow::build_settings_view() {
    auto* area = scroll_area(pages_, "settingsScroll");
    auto* page = new QWidget;
    auto* layout = page_layout(page);
    auto* appearance = card_frame(page);
    auto* visuals = panel_layout(appearance, 20, 16);
    auto* appearance_title = heading(appearance, Glyph::Light, QStringLiteral("外观与动效"));
    appearance_title->addStretch();
    appearance_title->addWidget(label(QStringLiteral("本次会话"), "pillNeutral", appearance));
    visuals->addLayout(appearance_title);
    auto* modes = new QHBoxLayout;
    modes->setSpacing(15);
    auto* previews = new QButtonGroup(appearance);
    for (int i = 0; i < 2; ++i) {
        auto* preview = new ThemePreview(i == 1, appearance);
        theme_previews_[i] = preview;
        modes->addWidget(preview, 2);
        previews->addButton(preview, i);
    }
    on_selected(previews, this, [this](int id) { set_dark_theme(id == 1); });
    modes->addSpacing(9);
    auto* motion = new QVBoxLayout;
    motion->setSpacing(6);
    auto* reduced = new Switch(QStringLiteral("减弱动效"), appearance);
    reduced->setObjectName("reduceMotion");
    reduced->setChecked(property("reduceMotion").toBool());
    connect(reduced, &QCheckBox::toggled, this, [this](bool on) {
        setProperty("reduceMotion", on);
        transition_->finish();
        island_->sync_motion();
        central_->update();
    });
    motion->addStretch();
    motion->addWidget(reduced);
    motion->addWidget(paragraph(QStringLiteral("关闭转场、粒子和回弹，保留诊断进度与状态提示。启动时跟随 Windows 动画设置。"), "muted", appearance));
    motion->addStretch();
    modes->addLayout(motion, 5);
    visuals->addLayout(modes);
    layout->addWidget(appearance);

    auto* controls = new QHBoxLayout;
    controls->setSpacing(14);
    auto* net = card_frame(page);
    auto* network = panel_layout(net, 20, 13);
    auto* net_title = heading(net, Glyph::Globe, QStringLiteral("探测范围"));
    net_title->addStretch();
    network->addLayout(net_title);
    public_settings_check_ = new Switch(QStringLiteral("允许公网目标（低频）"), net);
    public_settings_check_->setObjectName("settingsPublic");
    connect(public_settings_check_, &QCheckBox::toggled, public_check_, &QCheckBox::setChecked);
    connect(public_check_, &QCheckBox::toggled, public_settings_check_, &QCheckBox::setChecked);
    network->addWidget(public_settings_check_);
    network->addWidget(paragraph(QStringLiteral("默认只接受本机和私网 IP 地址，目标和显式代理端点遵循相同限制。此开关与总览同步。"), "body", net));
    network->addStretch();
    divider(network);
    network->addWidget(paragraph(QStringLiteral("显式代理失败时直接报告错误，不自动切换到直连。"), "muted", net));
    controls->addWidget(net, 1);
    auto* privacy = card_frame(page);
    auto* store = panel_layout(privacy, 20, 13);
    auto* data_title = heading(privacy, Glyph::Folder, QStringLiteral("本地数据"));
    data_title->addStretch();
    store->addLayout(data_title);
    history_enabled_check_ = new Switch(QStringLiteral("写入本地历史"), privacy);
    history_enabled_check_->setObjectName("recordHistory");
    history_enabled_check_->setChecked(true);
    connect(history_enabled_check_, &QCheckBox::toggled, this, [this](bool on) { history_enabled_ = on; });
    store->addWidget(history_enabled_check_);
    auto* path = elided(QDir::toNativeSeparators(QString::fromStdWString(history_store_->data_dir().wstring())), "body", privacy);
    path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    store->addWidget(path);
    store->addWidget(paragraph(QStringLiteral("关闭后停止写入新记录。历史仅在本机保存，导出需手动操作。"), "muted", privacy));
    store->addStretch();
    clear_history_btn_ = action(privacy, QStringLiteral("清空本地历史"), Glyph::Trash, "danger", Ink::Danger);
    clear_history_btn_->setObjectName("clearHistory");
    store->addWidget(clear_history_btn_, 0, Qt::AlignLeft);
    connect(clear_history_btn_, &QPushButton::clicked, this, &MainWindow::clear_local_history);
    controls->addWidget(privacy, 1);
    layout->addLayout(controls);
    auto* limits = card_frame(page);
    auto* notes = panel_layout(limits, 20, 11);
    auto* info = heading(limits, Glyph::Shield, QStringLiteral("只读与隐私"));
    info->addStretch();
    notes->addLayout(info);
    notes->addWidget(paragraph(QStringLiteral("直连仅关闭应用内代理继承，系统路由与 TUN 仍可能接管流量。ICMP 不走显式代理，超时也可能是目标禁用响应。"), "body", limits));
    notes->addWidget(paragraph(QStringLiteral("TLS 证书校验始终开启。NetScope 不修改网络设置，不上传日志、IP 或代理凭据。"), "body", limits));
    layout->addWidget(limits);
    layout->addStretch();
    area->setWidget(page);
    page->setAutoFillBackground(false);
    return area;
}

} // namespace netscope::gui
