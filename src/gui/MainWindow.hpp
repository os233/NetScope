#pragma once
#include "Engine.hpp"
#include "SessionModel.hpp"
#include "TrendChart.hpp"
#include <QBoxLayout>
#include <QGridLayout>
#include <QMainWindow>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <memory>
#include <string>
#include <thread>
#include <vector>

class QButtonGroup;
class QCheckBox;
class QComboBox;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QScrollArea;
class QSpinBox;
class QSplitter;
class QStackedWidget;
class QTableWidget;
class QTabWidget;
class QVBoxLayout;

namespace netscope::core { class CancellationToken; }
namespace netscope::storage { class HistoryStore; }

namespace netscope::gui {

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

protected:
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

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
    void clear_local_history();

signals:
    void result_ready(const QByteArray& json_line);
    void probe_finished();

private:
    void build_ui();
    QWidget* build_overview();
    QWidget* build_compare();
    QWidget* build_snapshot_view();
    QWidget* build_history_view();
    QWidget* build_settings_view();
    void apply_theme(bool dark);
    void update_compact_layout();
    void refresh_overview();
    void refresh_kpi();
    void refresh_charts();
    void refresh_group_cards();
    void refresh_history_table();
    void append_row(const core::ProbeResult& r);
    void set_config_enabled(bool enabled);
    void cancel_probe_if_running();
    bool build_jobs(std::vector<core::ProbeJob>& jobs,
                    core::ProbeConfig& cfg,
                    QString& error);
    void set_status_text(const QString& head, const QString& summary,
                         const QString& foot, const QString& pill, const QString& pill_role);
    QStringList time_labels(std::chrono::seconds window) const;

    QWidget* central_ = nullptr;
    QWidget* side_ = nullptr;
    QVBoxLayout* right_ = nullptr;
    QScrollArea* pages_scroll_ = nullptr;
    QPushButton* nav_buttons_[5]{};
    QPushButton* light_btn_ = nullptr;
    QPushButton* dark_btn_ = nullptr;
    QBoxLayout* theme_row_ = nullptr;
    QLabel* page_title_ = nullptr;
    QLabel* page_sub_ = nullptr;
    QPushButton* primary_btn_ = nullptr;
    QPushButton* export_btn_ = nullptr;
    QPushButton* clear_results_btn_ = nullptr;
    QLabel* history_warn_ = nullptr;
    QStackedWidget* pages_ = nullptr;

    // Compact config
    QGridLayout* cfg_grid_ = nullptr;
    QWidget* cfg_target_ = nullptr;
    QWidget* cfg_url_ = nullptr;
    QWidget* cfg_proxy_ = nullptr;
    QWidget* cfg_addr_ = nullptr;
    QWidget* cfg_timeout_ = nullptr;
    QWidget* cfg_icmp_ = nullptr;
    QWidget* cfg_concurrency_ = nullptr;
    QWidget* cfg_public_ = nullptr;
    QGridLayout* kpi_grid_ = nullptr;
    QWidget* metrics_panel_ = nullptr;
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
    QProgressBar* progress_ = nullptr;

    // KPI
    QFrame* status_card_ = nullptr;
    QLabel* status_head_ = nullptr;
    QLabel* status_pill_ = nullptr;
    QLabel* status_summary_ = nullptr;
    QLabel* status_foot_ = nullptr;
    QLabel* kpi_values_[5]{};
    QLabel* kpi_hints_[5]{};

    // Charts and bottom zone
    TrendChart* overview_chart_ = nullptr;
    TrendChart* compare_chart_ = nullptr;
    QComboBox* overview_target_ = nullptr;
    QComboBox* compare_target_ = nullptr;
    QButtonGroup* window_group_ = nullptr;
    QButtonGroup* metric_group_ = nullptr;
    QWidget* results_panel_ = nullptr;
    QWidget* snapshot_panel_ = nullptr;
    QSplitter* bottom_wide_ = nullptr;
    QTabWidget* bottom_tabs_ = nullptr;
    QTableWidget* table_ = nullptr;
    QScrollArea* compact_snapshot_area_ = nullptr;

    // Other views
    QScrollArea* compare_cards_area_ = nullptr;
    QScrollArea* snapshot_detail_area_ = nullptr;
    QTableWidget* history_table_ = nullptr;
    QLabel* history_count_ = nullptr;
    QLabel* data_dir_label_ = nullptr;

    std::unique_ptr<core::CancellationToken> token_;
    std::unique_ptr<storage::HistoryStore> history_store_;
    std::thread worker_;
    std::atomic<bool> running_{false};
    SessionModel session_;
    std::vector<core::ProbeResult> history_results_;
    core::SystemSnapshot snapshot_{};
    bool snapshot_valid_ = false;
    bool dark_theme_ = false;
    bool compact_ = false;
    int window_seconds_ = 300;
    bool show_p95_ = false;
    bool history_enabled_ = true;
    core::TimePoint run_started_at_ = core::Clock::now();
    RunProgress run_progress_;
    int run_ok_ = 0;
    int run_fail_ = 0;
    int history_append_failures_ = 0;
    bool history_warning_shown_ = false;
};

} // namespace netscope::gui
