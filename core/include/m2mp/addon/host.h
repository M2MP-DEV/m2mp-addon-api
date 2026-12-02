// SPDX-License-Identifier: MIT
#pragma once

// The interface a game source implements to use the core (docs/integration-server.md). The core knows no character,
// item or database; everything it needs from the game goes through this class.

#include <string>

namespace m2mp::addon
{
	enum LogLevel { LOG_INFO = 0, LOG_ERROR = 1 };

	class IHost
	{
	public:
		virtual ~IHost() {}
		// One line of the host's log.
		virtual void Log(int level, const std::string& text) = 0;
		// Seconds since an arbitrary start (steady is enough); used for the error budget of an addon.
		virtual long long NowSeconds() = 0;
		// Reads a whole file; false when it cannot be read.
		virtual bool ReadFile(const std::string& path, std::string& out) = 0;
	};
}
