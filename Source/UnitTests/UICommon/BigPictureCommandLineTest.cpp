// Copyright 2026 Dolphin Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <string>
#include <vector>

#include <OptionParser.h>
#include <gtest/gtest.h>

#include "Common/Config/Config.h"
#include "UICommon/CommandLineParse.h"

TEST(BigPictureCommandLineTest, GuiEntryCanLaunchWithoutAGame)
{
  Config::Init();
  auto parser = CommandLineParse::CreateParser(CommandLineParse::ParserOptions::IncludeGUIOptions);
  const auto& values =
      CommandLineParse::ParseArguments(parser.get(), std::vector<std::string>{"--big-picture"});
  EXPECT_TRUE(values.is_set("big_picture"));
  EXPECT_FALSE(values.is_set("exec"));
  EXPECT_FALSE(values.is_set("batch"));
  Config::Shutdown();
}

TEST(BigPictureCommandLineTest, BatchConflictIsRejectedBeforeCreatingAUserInterface)
{
  // Avoid EXPECT_EXIT: fast death tests fork() and deadlock once earlier suites have started
  // worker threads (libusb, etc.). optparse throws int(2) from OptionParser::error().
  auto parser = CommandLineParse::CreateParser(CommandLineParse::ParserOptions::IncludeGUIOptions);
  testing::internal::CaptureStderr();
  try
  {
    CommandLineParse::ParseArguments(
        parser.get(), std::vector<std::string>{"--big-picture", "--batch", "--exec", "game.iso"});
    FAIL() << "ParseArguments should reject --big-picture with --batch";
  }
  catch (int status)
  {
    EXPECT_EQ(status, 2);
  }
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_NE(err.find("--big-picture cannot be combined with --batch"), std::string::npos);
}

TEST(BigPictureCommandLineTest, NoGuiFrontendDoesNotAcceptTheGuiEntryOption)
{
  auto parser = CommandLineParse::CreateParser(CommandLineParse::ParserOptions::OmitGUIOptions);
  testing::internal::CaptureStderr();
  try
  {
    CommandLineParse::ParseArguments(parser.get(), std::vector<std::string>{"--big-picture"});
    FAIL() << "ParseArguments should reject --big-picture without GUI options";
  }
  catch (int status)
  {
    EXPECT_EQ(status, 2);
  }
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_NE(err.find("--big-picture"), std::string::npos);
}
