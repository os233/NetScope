#pragma once
#include "Engine.hpp"
#include "LocalTasks.hpp"
#include "SessionModel.hpp"
#include "TrendChart.hpp"
#include <QMainWindow>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

class QButtonGroup;
class QBoxLayout;
class QCheckBox;
class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QSplitter;
class QStackedWidget;
class QTabWidget;
class QTimer;

namespace netscope::core { class CancellationToken; }
namespace netscope::storage { class HistoryStore; struct HistoryRead; }

namespace netscope::gui {

class ActivityIsland;
class ResultTable;
class RevealPanel;
class TransitionLayer;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;

private slots:
    void start_or_cancel();
    void on_result_ready(const QByteArray& json_line);
    void on_finished();
    void select_view(int index);
    void set_dark_theme(bool dark);
    void set_window_seconds(int seconds);
    void set_show_p95(bool p95);
    void refresh_snapshot();
    void copy_snapshot();
    void clear_results();
    void export_csv();
    void export_json();
    void refresh_history();
    void export_history_csv();
    void export_history_json();
    void write_export(bool history, bool json, const QString& path);
    void clear_local_history();

signals:
    void result_ready(const QByteArray& json_line);
    void probe_finished();

private:
    void build_ui();
    QWidget* build_overview();
    QWidget* build_config(QWidget* parent);
    QWidget* build_metrics(QWidget* parent);
    QWidget* build_chart(QWidget* parent, bool compare);
    void build_results(QWidget* page);
    QWidget* build_compare();
    QWidget* build_snapshot_view();
    QWidget* build_history_view();
    QWidget* build_settings_view();
    void apply_theme(bool dark);
    void update_compact_layout();
    void update_config();
    void update_actions();
    void refresh_overview();
    void refresh_kpi();
    void refresh_charts();
    void refresh_group_cards();
    void load_history(bool notify);
    void display_history(const storage::HistoryRead& read);
    void save_history(const core::ProbeResult& result);
    void display_snapshot(core::Result<core::SystemSnapshot> snapshot);
    void filter_history();
    void append_row(const core::ProbeResult& r);
    void set_config_enabled(bool enabled);
    void cancel_probe_if_running();
    bool build_jobs(std::vector<core::ProbeJob>& jobs, core::ProbeConfig& cfg, QString& error);
    void set_status_text(const QString& head, const QString& summary, const QString& foot,
                         const QString& pill, const QString& pill_role);
    void export_results(bool history, bool json);
    QStringList time_labels(std::chrono::seconds window) const;

    QWidget* central_ = nullptr;
    QWidget* side_ = nullptr;
    QWidget* header_ = nullptr;
    QPushButton* nav_buttons_[5]{};
    QPushButton* light_btn_ = nullptr;
    QPushButton* dark_btn_ = nullptr;
    QPushButton* theme_previews_[2]{};
    QBoxLayout* theme_row_ = nullptr;
    QLabel* page_title_ = nullptr;
    QLabel* page_sub_ = nullptr;
    QPushButton* primary_btn_ = nullptr;
    QPushButton* export_btn_ = nullptr;
    QPushButton* clear_results_btn_ = nullptr;
    QPushButton* clear_history_btn_ = nullptr;
    QLabel* history_warn_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    ActivityIsland* island_ = nullptr;
    TransitionLayer* transition_ = nullptr;
    bool first_show_ = true;

    QLineEdit* target_edit_ = nullptr;
    QLineEdit* url_edit_ = nullptr;
    QLineEdit* http_proxy_edit_ = nullptr;
    QLineEdit* socks5_proxy_edit_ = nullptr;
    QSpinBox* timeout_spin_ = nullptr;
    QSpinBox* icmp_samples_spin_ = nullptr;
    QSpinBox* concurrency_spin_ = nullptr;
    QCheckBox* public_check_ = nullptr;
    QCheckBox* public_settings_check_ = nullptr;
    QCheckBox* history_enabled_check_ = nullptr;
    QPushButton* direct_chip_ = nullptr;
    QPushButton* http_chip_ = nullptr;
    QPushButton* socks_chip_ = nullptr;
    QPushButton* advanced_ = nullptr;
    RevealPanel* proxy_fields_ = nullptr;
    RevealPanel* options_ = nullptr;
    QLabel* scope_hint_ = nullptr;

    QFrame* status_card_ = nullptr;
    QLabel* status_head_ = nullptr;
    QLabel* status_pill_ = nullptr;
    QLabel* status_summary_ = nullptr;
    QLabel* status_foot_ = nullptr;
    QLabel* kpi_values_[5]{};
    QLabel* kpi_hints_[5]{};
    QStackedWidget* latency_panel_ = nullptr;
    QLabel* grouping_caption_ = nullptr;
    QLabel* result_count_ = nullptr;
    TrendChart* overview_chart_ = nullptr;
    TrendChart* compare_chart_ = nullptr;
    QComboBox* overview_target_ = nullptr;
    QComboBox* compare_target_ = nullptr;
    QButtonGroup* window_groups_[2]{};
    QButtonGroup* metric_groups_[2]{};
    QWidget* results_panel_ = nullptr;
    QWidget* snapshot_panel_ = nullptr;
    QSplitter* bottom_wide_ = nullptr;
    QTabWidget* bottom_tabs_ = nullptr;
    ResultTable* table_ = nullptr;
    QScrollArea* compact_snapshot_area_ = nullptr;
    QScrollArea* compare_cards_area_ = nullptr;
    QLabel* group_count_ = nullptr;
    QScrollArea* snapshot_detail_area_ = nullptr;
    QLabel* snapshot_time_ = nullptr;
    ResultTable* history_table_ = nullptr;
    QLabel* history_count_ = nullptr;
    QLineEdit* history_search_ = nullptr;
    QTimer* refresh_timer_ = nullptr;

    std::unique_ptr<core::CancellationToken> token_;
    std::unique_ptr<storage::HistoryStore> history_store_;
    LocalTasks local_tasks_{this};
    core::CancellationToken history_request_;
    core::CancellationToken snapshot_request_;
    std::thread worker_;
    std::atomic<bool> running_{false};
    SessionModel session_;
    std::size_t history_total_ = 0;
    std::size_t history_skipped_ = 0;
    bool history_loading_ = false;
    bool history_clearing_ = false;
    QString history_error_;
    bool exporting_ = false;
    int pending_writes_ = 0;
    bool finish_pending_ = false;
    bool close_pending_ = false;
    core::SystemSnapshot snapshot_{};
    bool snapshot_valid_ = false;
    bool snapshot_loading_ = false;
    bool snapshot_notify_ = false;
    bool copy_pending_ = false;
    bool dark_theme_ = false;
    bool compact_ = false;
    int window_seconds_ = 300;
    bool show_p95_ = false;
    bool history_enabled_ = true;
    RunProgress run_progress_;
    int run_ok_ = 0;
    int run_fail_ = 0;
    int history_append_failures_ = 0;
    bool history_warning_shown_ = false;
};

} // namespace netscope::gui
