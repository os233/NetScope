#include "SnapshotCards.hpp"
#include "Redaction.hpp"
#include "Widgets.hpp"
#include <QGridLayout>
#include <QRegularExpression>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>

namespace netscope::gui {
namespace {

struct Row { QString key, value; };

QString mask_list(const std::vector<std::string>& items) {
    QStringList out;
    for (const auto& address : items) out += QString::fromStdString(core::mask_ip(address));
    return out.isEmpty() ? QStringLiteral("—") : out.join(QStringLiteral(" · "));
}

// WinINet may return a semicolon-separated list of scheme=host:port entries.
// Strip the authority first: passing the whole string to an IP-only masker can
// mistake a port delimiter for IPv6 and leave the IPv4 address visible.
QString masked_servers(const core::SystemProxyInfo& proxy) {
    const auto raw = QString::fromStdString(core::redact_credentials(proxy.server_redacted));
    QStringList items;
    for (auto endpoint : raw.split(QRegularExpression(QStringLiteral("[;\\s]+")), Qt::SkipEmptyParts)) {
        const int eq = static_cast<int>(endpoint.indexOf('='));
        if (eq >= 0) endpoint.remove(0, eq + 1);
        if (!endpoint.contains("://")) endpoint.prepend("http://");
        const QUrl url(endpoint);
        if (!url.isValid() || url.host().isEmpty()) {
            items << QStringLiteral("已隐藏");
            continue;
        }
        const QString masked = QString::fromStdString(core::mask_ip(url.host().toStdString()));
        items << (url.port() > 0 ? QStringLiteral("%1  ·  端口 %2").arg(masked).arg(url.port()) : masked);
    }
    return items.isEmpty() ? QStringLiteral("—") : items.join(QStringLiteral("  /  "));
}

QWidget* make_card(QWidget* parent, Glyph glyph, const QString& title, const QString& state,
                   const char* role, const std::vector<Row>& rows, const QString& hint) {
    auto* box = new DeckCard(parent);
    auto* layout = new QVBoxLayout(box);
    layout->setContentsMargins(20, 17, 20, 17);
    layout->setSpacing(10);
    auto* top = new QHBoxLayout;
    top->setSpacing(10);
    top->addWidget(badge(box, glyph, 36));
    top->addWidget(label(title, "cardTitle", box));
    top->addStretch();
    top->addWidget(label(state, role, box), 0, Qt::AlignVCenter);
    layout->addLayout(top);
    auto* line = card_frame(box, "divider");
    line->setFixedHeight(1);
    layout->addWidget(line);
    for (const auto& row : rows) {
        auto* item = new QHBoxLayout;
        auto* key = label(row.key, "muted", box);
        key->setFixedWidth(92);
        item->addWidget(key);
        item->addWidget(elided(row.value.isEmpty() ? QStringLiteral("—") : row.value, "body", box), 1);
        layout->addLayout(item, 1);
    }
    layout->addWidget(paragraph(hint, "muted", box));
    return box;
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
    QString server = masked_servers(p);
    QString sub = QStringLiteral("服务器: %1 · 绕过 %2 · 不修改配置")
        .arg(server.isEmpty() ? QStringLiteral("—") : server,
             p.bypass.empty() ? QStringLiteral("0 条") : QStringLiteral("已配置"));
    return {title, sub};
}

} // namespace

QWidget* build_snapshot_compact(const core::SystemSnapshot& snap, bool /*dark*/, QWidget* parent) {
    auto* box = new QWidget(parent);
    auto* lay = new QVBoxLayout(box);
    lay->setContentsMargins(0, 0, 3, 0);
    lay->setSpacing(2);
    auto add = [&](Glyph glyph, const QString& key, const std::pair<QString, QString>& info) {
        auto* row = new QHBoxLayout;
        row->setContentsMargins(1, 5, 1, 5);
        row->setSpacing(8);
        row->addWidget(badge(box, glyph, 17, Ink::Subtle));
        auto* name = label(key, "muted", box);
        name->setFixedWidth(58);
        row->addWidget(name);
        auto* value = elided(info.first, "body", box);
        value->setToolTip((info.first + "\n" + info.second).toHtmlEscaped());
        row->addWidget(value, 1);
        lay->addLayout(row, 1);
    };
    add(Glyph::Network, "网卡", adapter_summary(snap));
    add(Glyph::Globe, "DNS", dns_summary(snap));
    add(Glyph::Route, "默认路由", route_summary(snap));
    add(Glyph::Server, "系统代理", proxy_summary(snap));
    return box;
}

QWidget* build_snapshot_detail(const core::SystemSnapshot& snap, bool /*dark*/, QWidget* parent) {
    auto* box = new QWidget(parent);
    auto* grid = new QGridLayout(box);
    grid->setContentsMargins(0, 0, 0, 0);
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(10);
    grid->setColumnStretch(0, 1);
    grid->setColumnStretch(1, 1);
    const auto connected = std::find_if(snap.adapters.begin(), snap.adapters.end(),
                                        [](const auto& adapter) { return adapter.up; });
    const bool up = connected != snap.adapters.end();
    std::vector<Row> nic_rows;
    if (!snap.adapters.empty()) {
        const auto& a = up ? *connected : snap.adapters.front();
        nic_rows = {
            {"接口名称", QString::fromStdString(a.name)},
            {"IPv4 地址", mask_list(a.ipv4)},
            {"IPv6 地址", mask_list(a.ipv6)},
            {"MAC 地址", QString::fromStdString(a.mac_masked)}
        };
    } else {
        nic_rows.push_back({"接口名称", "未读取到网卡"});
    }
    grid->addWidget(make_card(box, Glyph::Network, "网卡", up ? "已连接" : "未连接",
        up ? "pillOk" : "pillNeutral", nic_rows,
        QStringLiteral("共 %1 个网络接口，优先展示已连接的接口。").arg(snap.adapters.size())), 0, 0);

    QStringList servers, suffixes;
    std::size_t total = 0;
    for (const auto& d : snap.dns) {
        total += d.servers.size();
        for (const auto& server : d.servers) servers << QString::fromStdString(core::mask_ip(server));
        if (!d.suffix.empty()) suffixes << QString::fromStdString(d.suffix);
    }
    suffixes.removeDuplicates();
    grid->addWidget(make_card(box, Glyph::Globe, "DNS", "已脱敏", "pillInfo",
        {{"服务器 1", servers.value(0)}, {"服务器 2", servers.value(1)},
         {"其他条目", QString::number(total > 2 ? total - 2 : 0)}, {"连接后缀", suffixes.join(" · ")}},
        QStringLiteral("仅展示系统配置，不记录 DNS 查询内容。")), 0, 1);

    std::vector<Row> routes;
    if (snap.routes.empty()) routes.push_back({"默认路由", "未读取到路由"});
    else {
        const auto& route = snap.routes.front();
        routes = {{"目的网络", QString::fromStdString(route.destination)},
                  {"网关", QString::fromStdString(core::mask_ip(route.gateway))},
                  {"绑定接口", QString::fromStdString(route.interface_name)},
                  {"跃点数", QString::number(route.metric)}};
    }
    grid->addWidget(make_card(box, Glyph::Route, "默认路由",
        QStringLiteral("%1 条").arg(snap.routes.size()), "pillNeutral", routes,
        QStringLiteral("展示首条默认路由。直连仍可能由系统 TUN 接管。")), 1, 0);

    const auto& proxy = snap.proxy;
    grid->addWidget(make_card(box, Glyph::Server, "系统代理", proxy.enabled ? "已启用" : "未启用",
        proxy.enabled ? "pillWarn" : "pillNeutral",
        {{"服务器", masked_servers(proxy)}, {"绕过列表", proxy.bypass.empty() ? "未配置" : "已配置（隐藏内容）"},
         {"配置来源", QString::fromStdString(proxy.source)}, {"访问权限", "只读"}},
        QStringLiteral("显式代理需要单独选择，失败时不自动切换到直连。")), 1, 1);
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
