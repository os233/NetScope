#include "SnapshotCards.hpp"
#include "Redaction.hpp"
#include "Theme.hpp"
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QResizeEvent>
#include <QStringList>
#include <QVBoxLayout>
#include <algorithm>

namespace netscope::gui {
namespace {

struct Row { QString key, value, accent; };

QString mask_list(const std::vector<std::string>& items, const char* sep = " · ") {
    if (items.empty()) return QStringLiteral("—");
    QStringList out;
    for (const auto& s : items) out += QString::fromStdString(core::mask_ip(s));
    return out.join(QString::fromUtf8(sep));
}

class ElidedLabel : public QLabel {
public:
    explicit ElidedLabel(QWidget* parent) : QLabel(parent) {}

    void setFullText(const QString& text) {
        full_ = text;
        setToolTip(text);
        elide();
    }

protected:
    void resizeEvent(QResizeEvent* event) override {
        QLabel::resizeEvent(event);
        elide();
    }

private:
    void elide() {
        const QFontMetrics fm(font());
        setText(fm.elidedText(full_, Qt::ElideRight, qMax(10, contentsRect().width())));
    }

    QString full_;
};

QLabel* elided_label(const QString& text, const QString& role, bool dark, QWidget* parent) {
    auto* lb = new ElidedLabel(parent);
    lb->setProperty("role", role);
    lb->setFullText(text);
    lb->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    Q_UNUSED(dark);
    return lb;
}

QWidget* make_card(const QString& title, const QString& badge, const QString& badge_role,
                   const std::vector<Row>& rows, bool dark, bool compact, QWidget* parent) {
    const auto& t = tokens(dark);
    auto* card = new QFrame(parent);
    card->setObjectName("subtleBox");
    auto* lay = new QVBoxLayout(card);
    lay->setContentsMargins(compact ? 8 : 12, compact ? 7 : 11, compact ? 8 : 12, compact ? 7 : 11);
    lay->setSpacing(compact ? 3 : 6);

    auto* head = new QHBoxLayout();
    auto* bar = new QFrame(card);
    bar->setFixedSize(3, compact ? 12 : 18);
    bar->setStyleSheet(QStringLiteral("background:%1;border-radius:2px;").arg(color_hex(t.accent)));
    head->addWidget(bar);
    auto* title_lb = new QLabel(title, card);
    title_lb->setProperty("role", compact ? "cardTitle" : "statusHead");
    head->addWidget(title_lb);
    if (!badge.isEmpty()) {
        auto* pill = new QLabel(badge, card);
        pill->setProperty("role", badge_role);
        head->addWidget(pill, 0, Qt::AlignRight);
    }
    head->addStretch(1);
    lay->addLayout(head);

    for (const auto& r : rows) {
        auto* row = new QHBoxLayout();
        row->setSpacing(8);
        auto* k = new QLabel(r.key, card);
        k->setProperty("role", "kpiLabel");
        k->setFixedWidth(compact ? 68 : 124);
        auto* v = elided_label(r.value, r.accent.isEmpty() ? "cap" : r.accent, dark, card);
        row->addWidget(k);
        row->addWidget(v, 1);
        lay->addLayout(row);
    }
    return card;
}

std::pair<QString, QString> adapter_summary(const core::SystemSnapshot& snap) {
    if (snap.adapters.empty()) return {"未检测到网卡", "只读快照为空"};
    QStringList names;
    QStringList v4, v6;
    for (const auto& a : snap.adapters) {
        if (!a.up) continue;
        names << QString::fromStdString(a.name);
        for (const auto& ip : a.ipv4) v4 << QString::fromStdString(core::mask_ip(ip));
        for (const auto& ip : a.ipv6) v6 << QString::fromStdString(core::mask_ip(ip));
    }
    if (names.isEmpty()) {
        for (const auto& a : snap.adapters) names << QString::fromStdString(a.name);
    }
    QString sub = QStringLiteral("IPv4: ") + (v4.isEmpty() ? QStringLiteral("—") : v4.join(QStringLiteral(" · ")));
    if (!v6.isEmpty()) sub += QStringLiteral("  |  IPv6: ") + v6.join(QStringLiteral(" · "));
    return {names.join(QStringLiteral(" · ")), sub};
}

std::pair<QString, QString> dns_summary(const core::SystemSnapshot& snap) {
    QStringList servers;
    QString suffix;
    for (const auto& d : snap.dns) {
        if (suffix.isEmpty()) suffix = QString::fromStdString(d.suffix);
        for (const auto& s : d.servers) servers << QString::fromStdString(core::mask_ip(s));
    }
    servers.removeDuplicates();
    QString title = servers.isEmpty() ? QStringLiteral("未读取到 DNS") : servers.join(QStringLiteral(" · "));
    return {title, QStringLiteral("连接后缀: %1 · 不记录查询内容").arg(suffix.isEmpty() ? QStringLiteral("—") : suffix)};
}

std::pair<QString, QString> route_summary(const core::SystemSnapshot& snap) {
    if (snap.routes.empty()) return {"未读取到默认路由", "直连不能绕过系统级 TUN/路由"};
    const auto& r = snap.routes.front();
    QString title = QStringLiteral("网关 %1 · 跃点 %2")
        .arg(QString::fromStdString(core::mask_ip(r.gateway))).arg(r.metric);
    QString sub = QStringLiteral("接口: %1 · 默认路由 %2 · 不声称绕过系统级 TUN")
        .arg(QString::fromStdString(r.interface_name), QString::fromStdString(r.destination));
    return {title, sub};
}

std::pair<QString, QString> proxy_summary(const core::SystemSnapshot& snap) {
    const auto& p = snap.proxy;
    QString title = p.enabled ? QStringLiteral("系统代理已启用（只读）") : QStringLiteral("系统代理未启用");
    QString server = QString::fromStdString(core::mask_ip(core::redact_credentials(p.server_redacted)));
    QString sub = QStringLiteral("服务器: %1 · 绕过 %2 · 不修改配置")
        .arg(server.isEmpty() ? QStringLiteral("—") : server,
             p.bypass.empty() ? QStringLiteral("0 条") : QStringLiteral("已配置"));
    return {title, sub};
}

} // namespace

QWidget* build_snapshot_compact(const core::SystemSnapshot& snap, bool dark, QWidget* parent) {
    auto* box = new QWidget(parent);
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(0, 0, 0, 0);
    lay->setSpacing(7);
    const auto defs = std::vector<std::pair<QString, std::pair<QString, QString>>>{
        {"网卡", adapter_summary(snap)},
        {"DNS", dns_summary(snap)},
        {"默认路由", route_summary(snap)},
        {"系统代理", proxy_summary(snap)}
    };
    for (const auto& [title, info] : defs) {
        auto* card = new QFrame(box);
        card->setObjectName("subtleBox");
        auto* h = new QHBoxLayout(card);
        h->setContentsMargins(9, 7, 9, 7);
        auto* bar = new QFrame(card);
        bar->setFixedSize(3, 30);
        bar->setStyleSheet(QStringLiteral("background:%1;border-radius:2px;").arg(color_hex(tokens(dark).accent)));
        h->addWidget(bar);
        auto* txt = new QVBoxLayout();
        txt->setSpacing(2);
        txt->addWidget(elided_label(title + QStringLiteral(" · ") + info.first, "cardTitle", dark, card));
        txt->addWidget(elided_label(info.second, "cap", dark, card));
        h->addLayout(txt, 1);
        lay->addWidget(card);
    }
    lay->addStretch(1);
    return box;
}

QWidget* build_snapshot_detail(const core::SystemSnapshot& snap, bool dark, QWidget* parent) {
    auto* box = new QWidget(parent);
    auto* grid = new QGridLayout(box);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(14);

    std::vector<Row> nic_rows;
    if (snap.adapters.empty()) {
        nic_rows.push_back({"接口", "—", ""});
    } else {
        const auto& a = snap.adapters.front();
        nic_rows = {
            {"接口名称", QString::fromStdString(a.name), ""},
            {"链路状态", a.up ? QStringLiteral("已连接") : QStringLiteral("未连接"), a.up ? "pillOk" : ""},
            {"IPv4 地址", mask_list(a.ipv4), ""},
            {"IPv6 地址", mask_list(a.ipv6), ""},
            {"MAC 地址", QString::fromStdString(a.mac_masked), ""},
            {"其他网卡", QString::number(static_cast<int>(snap.adapters.size()) - 1) + QStringLiteral(" 个"), ""}
        };
    }
    QStringList dns_primary, dns_secondary;
    for (const auto& d : snap.dns) {
        for (std::size_t i = 0; i < d.servers.size(); ++i) {
            (i == 0 ? dns_primary : dns_secondary) << QString::fromStdString(core::mask_ip(d.servers[i]));
        }
    }
    std::vector<Row> dns_rows = {
        {"主 DNS", dns_primary.isEmpty() ? QStringLiteral("—") : dns_primary.first(), ""},
        {"备用 DNS", dns_secondary.isEmpty() ? QStringLiteral("—") : dns_secondary.first(), ""},
        {"其他服务器", QString::number(std::max(0, static_cast<int>(dns_primary.size() + dns_secondary.size()) - 2)) + QStringLiteral(" 个"), ""},
        {"连接后缀", snap.dns.empty() || snap.dns.front().suffix.empty() ? QStringLiteral("—") : QString::fromStdString(snap.dns.front().suffix), ""},
        {"隐私", "不记录 DNS 查询内容与解析历史", ""}
    };
    std::vector<Row> route_rows;
    if (snap.routes.empty()) route_rows.push_back({"默认路由", "未读取到", ""});
    else {
        const auto& r = snap.routes.front();
        route_rows = {
            {"目的", QString::fromStdString(r.destination), ""},
            {"网关", QString::fromStdString(core::mask_ip(r.gateway)), ""},
            {"绑定接口", QString::fromStdString(r.interface_name), ""},
            {"跃点数", QString::number(r.metric), ""},
            {"边界", "直连不能绕过系统级 TUN/路由", "pillWarn"}
        };
    }
    std::vector<Row> proxy_rows = {
        {"启用状态", snap.proxy.enabled ? QStringLiteral("已启用（只读快照）") : QStringLiteral("未启用"),
         snap.proxy.enabled ? "pillWarn" : ""},
        {"服务器", QString::fromStdString(core::mask_ip(core::redact_credentials(snap.proxy.server_redacted))), ""},
        {"绕过列表", snap.proxy.bypass.empty() ? QStringLiteral("0 条") : QStringLiteral("已配置（脱敏）"), ""},
        {"配置来源", QString::fromStdString(snap.proxy.source), ""},
        {"边界", "显式代理失败绝不静默回退；不修改配置", "pillInfo"}
    };
    grid->addWidget(make_card("网卡", snap.adapters.empty() ? "无" : (snap.adapters.front().up ? "已连接" : "未连接"),
                              snap.adapters.empty() ? "pillWarn" : (snap.adapters.front().up ? "pillOk" : "pillWarn"),
                              nic_rows, dark, false, box), 0, 0);
    grid->addWidget(make_card("DNS", "已脱敏", "pillInfo", dns_rows, dark, false, box), 0, 1);
    grid->addWidget(make_card("默认路由", "双栈/单栈", "pillInfo", route_rows, dark, false, box), 1, 0);
    grid->addWidget(make_card("系统代理", snap.proxy.enabled ? "已启用" : "未启用",
                              snap.proxy.enabled ? "pillWarn" : "pillOk", proxy_rows, dark, false, box), 1, 1);
    return box;
}

QString snapshot_plain_summary(const core::SystemSnapshot& snap) {
    const auto [nic, nic_sub] = adapter_summary(snap);
    const auto [dns, dns_sub] = dns_summary(snap);
    const auto [route, route_sub] = route_summary(snap);
    const auto [proxy, proxy_sub] = proxy_summary(snap);
    return QStringLiteral("NetScope 只读系统快照（已脱敏）\n网卡: %1 | %2\nDNS: %3 | %4\n路由: %5 | %6\n代理: %7 | %8\n直连探测不能绕过系统级 TUN。")
        .arg(nic, nic_sub, dns, dns_sub, route, route_sub, proxy, proxy_sub);
}

} // namespace netscope::gui
