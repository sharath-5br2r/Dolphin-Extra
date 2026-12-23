// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include "Core/HW/GCMemcard/RcloneUtils.h"

#include <chrono>
#include <cstdlib>
#include <mutex>
#include <string>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#else
#include <io.h>
#include <windows.h>
#define X_OK 0
#define access _access
#endif

#include "Common/DynamicLibrary.h"
#include <picojson.h>

#include "Common/CommonPaths.h"
#include "Common/FileUtil.h"
#include "Common/IOFile.h"
#include "Common/StringUtil.h"
#include "Core/Config/MainSettings.h"
#include "Core/ConfigManager.h"
#include "Core/HW/GCMemcard/CloudSync.h"

namespace Memcard
{
struct RcloneRPCResult
{
  char* Output;
  int Status;
};

#ifdef HAVE_STATIC_RCLONE
extern "C" {
void RcloneInitialize();
void RcloneFinalize();
RcloneRPCResult RcloneRPC(char* method, char* input);
void RcloneFreeString(char* str);
}
#endif

using RcloneInitializeFn = void (*)();
using RcloneFinalizeFn = void (*)();
using RcloneRPCFn = RcloneRPCResult (*)(char* method, char* input);
using RcloneFreeStringFn = void (*)(char* str);

static std::mutex s_librclone_mutex;
static bool s_librclone_initialized = false;
static RcloneInitializeFn s_rclone_init = nullptr;
static RcloneFinalizeFn s_rclone_finalize = nullptr;
static RcloneRPCFn s_rclone_rpc = nullptr;
static RcloneFreeStringFn s_rclone_free = nullptr;

std::string GetRcloneConfigPath()
{
  const std::string custom_config = Config::Get(Config::MAIN_CLOUDSYNC_CONFIG_FILE);
  if (!custom_config.empty() && File::Exists(custom_config))
    return custom_config;

  const std::string user_conf = File::GetUserPath(D_USER_IDX) + "rclone.conf";
  if (File::Exists(user_conf))
    return user_conf;

  // If a custom path was specified even if not yet created, prefer it
  if (!custom_config.empty())
    return custom_config;

  return user_conf;
}

static std::string GetRcloneLogPath()
{
  return File::GetUserPath(D_LOGS_IDX) + "rclone.log";
}

static void AppendRcloneLog(std::string_view line)
{
  const std::string log_path = GetRcloneLogPath();
  File::CreateFullPath(log_path);
  File::IOFile f(log_path, "ab");
  if (f)
  {
    f.WriteBytes(line.data(), line.size());
    f.WriteBytes("\n", 1);
  }
}

static bool EnsureLibrcloneLoaded()
{
  if (s_librclone_initialized)
    return true;

#ifdef HAVE_STATIC_RCLONE
  const std::string log_path = GetRcloneLogPath();
  File::CreateFullPath(log_path);
#ifdef _WIN32
  _putenv_s("RCLONE_LOG_FILE", log_path.c_str());
#else
  setenv("RCLONE_LOG_FILE", log_path.c_str(), 1);
#endif

  s_rclone_init = &RcloneInitialize;
  s_rclone_finalize = &RcloneFinalize;
  s_rclone_rpc = &RcloneRPC;
  s_rclone_free = &RcloneFreeString;
  s_rclone_init();

  // Also set log.File via options/set.
  picojson::object log_opts;
  log_opts["File"] = picojson::value(log_path);
  picojson::object opts_in;
  opts_in["log"] = picojson::value(log_opts);
  std::string opts_method = "options/set";
  std::string opts_json = picojson::value(opts_in).serialize();
  RcloneRPCResult opt_res = s_rclone_rpc(opts_method.data(), opts_json.data());
  if (opt_res.Output)
  {
    if (s_rclone_free)
      s_rclone_free(opt_res.Output);
    else
      std::free(opt_res.Output);
  }

  s_librclone_initialized = true;
  return true;
#else
  return false;
#endif
}

std::optional<std::string> RcloneRPC(const std::string& method, const std::string& json_input)
{
  return RcloneRPCWithError(method, json_input, nullptr);
}

std::optional<std::string> RcloneRPCWithError(const std::string& method,
                                              const std::string& json_input,
                                              std::string* error_out)
{
  std::lock_guard<std::mutex> lock(s_librclone_mutex);

  if (EnsureLibrcloneLoaded() && s_rclone_rpc)
  {
    std::string in = json_input.empty() ? "{}" : json_input;
    std::string m = method;
    RcloneRPCResult res = s_rclone_rpc(m.data(), in.data());
    if (res.Output)
    {
      std::string out(res.Output);
      if (s_rclone_free)
        s_rclone_free(res.Output);
      else
        std::free(res.Output);

      if (res.Status == 200 || res.Status == 0)
      {
        AppendRcloneLog(fmt::format("[OK] {} ({})", method, res.Status));
        return out;
      }

      AppendRcloneLog(fmt::format("[ERR] {} ({}): {}", method, res.Status, out));

      if (error_out)
      {
        picojson::value val;
        if (picojson::parse(val, out).empty() && val.is<picojson::object>())
        {
          const auto& obj = val.get<picojson::object>();
          if (const auto it = obj.find("error"); it != obj.end() && it->second.is<std::string>())
          {
            *error_out = it->second.get<std::string>();
            return std::nullopt;
          }
        }
        *error_out = out;
      }
      return std::nullopt;
    }
  }

  if (error_out)
    *error_out = "librclone is not available in this build.";
  return std::nullopt;
}

bool ReconnectRcloneRemote(const std::string& remote_name, std::string* error_out)
{
  picojson::object params;
  params["config_refresh_token"] = picojson::value(std::string("true"));
  params["config_is_local"] = picojson::value(std::string("true"));

  picojson::object opt;
  opt["nonInteractive"] = picojson::value(false);
  opt["noOutput"] = picojson::value(true);

  picojson::object input;
  input["name"] = picojson::value(remote_name);
  input["parameters"] = picojson::value(params);
  input["opt"] = picojson::value(opt);

  return RcloneRPCWithError("config/update", picojson::value(input).serialize(), error_out)
      .has_value();
}

bool TestRcloneRemote(const std::string& remote_name, std::string* error_out)
{
  picojson::object input;
  input["fs"] = picojson::value(remote_name + ":");
  const std::string serialized = picojson::value(input).serialize();

  std::string err;
  if (RcloneRPCWithError("operations/about", serialized, &err).has_value())
    return true;

  // Some backends do not support operations/about; fall back to operations/list.
  picojson::object list_in;
  list_in["fs"] = picojson::value(remote_name + ":");
  list_in["remote"] = picojson::value(std::string(""));
  std::string list_err;
  if (RcloneRPCWithError("operations/list", picojson::value(list_in).serialize(), &list_err)
          .has_value())
    return true;

  if (error_out)
    *error_out = !err.empty() ? err : list_err;
  return false;
}
}  // namespace Memcard
