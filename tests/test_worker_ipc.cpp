#include "harness.hpp"
#include "core/worker_ipc.hpp"

TEST(parses_install_and_stop) {
  WorkerCommand cmd;
  CHECK(parse_worker_command("install /data/pkg/a.pkg\r\n", cmd));
  CHECK(cmd.kind == WorkerCommand::Kind::Install);
  CHECK_EQ(cmd.path, std::string("/data/pkg/a.pkg"));
  CHECK(parse_worker_command("stop", cmd));
  CHECK(cmd.kind == WorkerCommand::Kind::Stop);
  CHECK(!parse_worker_command("", cmd));
  CHECK(!parse_worker_command("frobnicate", cmd));
}

TEST(round_trips_command_lines) {
  WorkerCommand cmd;
  CHECK(parse_worker_command(worker_command_line({WorkerCommand::Kind::Install, "/data/pkg/x.pkg"}), cmd));
  CHECK_EQ(cmd.path, std::string("/data/pkg/x.pkg"));
  CHECK_EQ(worker_command_line({WorkerCommand::Kind::Stop, ""}), std::string("stop"));
}

TEST(installable_paths_only) {
  CHECK(is_installable_path("/data/pkg/game.pkg"));
  CHECK(!is_installable_path("/data/pkg/game.zip"));
  CHECK(!is_installable_path("/data/pacman/config.json"));
  CHECK(!is_installable_path("/data/pkg/../pacman/config.json"));
  CHECK(!is_installable_path("relative.pkg"));
}

TEST(result_lines) {
  CHECK_EQ(worker_result_line(true, "task 12 started"), std::string("ok task 12 started"));
  CHECK_EQ(worker_result_line(false, "0x80990039"), std::string("err 0x80990039"));
}

TEST(next_command_number_scans_all_names) {
  CHECK_EQ(next_command_number({"1.cmd", "3.cmd", "2.txt", "junk"}), 4);
  CHECK_EQ(next_command_number({}), 1);
}

TEST(heartbeat_freshness) {
  CHECK(heartbeat_fresh(0));
  CHECK(heartbeat_fresh(10000));
  CHECK(!heartbeat_fresh(10001));
}
