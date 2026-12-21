// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Opt-in, local-only Windows Named Pipe bridge (\\.\pipe\ShutterSix_MCP_v1) for AI MCP agents.
// Zero network sockets (PIPE_REJECT_REMOTE_CLIENTS), disabled by default ([mcp] enabled=0).

namespace s6::mcp {

inline constexpr wchar_t kPipeName[] = L"\\\\.\\pipe\\ShutterSix_MCP_v1";

// Starts or stops the local Named Pipe worker thread according to ShutterSix.ini ([mcp] enabled).
void SetEnabled(bool enabled);

// True while the local Named Pipe server thread is active and listening.
bool IsRunning() noexcept;

// True while a local MCP client is connected or has communicated recently.
bool IsClientConnected() noexcept;

// Loader-lock safe teardown for DLL_PROCESS_DETACH (signals stop event only, never joins).
void ShutdownForProcessExit() noexcept;

} // namespace s6::mcp
