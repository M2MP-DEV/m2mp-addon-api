// SPDX-License-Identifier: MIT
#include <m2mp/addon/brake.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>

#include <fcntl.h>
#ifdef _WIN32
#include <io.h>
#include <sys/stat.h>
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace m2mp::addon
{
	namespace
	{
		std::string Escape(const std::string& text)
		{
			std::string out;
			for (unsigned char c : text)
			{
				if (c == '"' || c == '\\')
					out += std::string("\\") + static_cast<char>(c);
				else if (c < 0x20)
					out += ' ';
				else
					out += static_cast<char>(c);
			}
			return out;
		}
	}

	bool Brake::OnError(const std::string& addon, long long nowSeconds, BrakeStop& stop)
	{
		if (IsStopped(addon))
			return false;
		std::vector<long long>& errors = m_tracks[addon].errors;
		errors.push_back(nowSeconds);
		size_t old = 0;
		while (old < errors.size() && nowSeconds - errors[old] > static_cast<long long>(m_config.windowSeconds))
			++old;
		errors.erase(errors.begin(), errors.begin() + old);
		if (errors.size() <= m_config.errorsPerWindow)
			return false;
		stop.addon = addon;
		stop.reason = "more than " + std::to_string(m_config.errorsPerWindow) + " errors in " + std::to_string(m_config.windowSeconds) + " seconds";
		m_stopped[addon] = stop.reason;
		return true;
	}

	bool Brake::OnMinute(const std::string& addon, unsigned long long micros, BrakeStop& stop)
	{
		if (IsStopped(addon) || m_config.budgetMicrosPerMinute == 0)
			return false;
		unsigned& over = m_tracks[addon].overMinutes;
		over = micros > m_config.budgetMicrosPerMinute ? over + 1 : 0;
		if (over < m_config.budgetMinutes)
			return false;
		stop.addon = addon;
		stop.reason = "events took more than " + std::to_string(m_config.budgetMicrosPerMinute / 1000) + " ms per minute for "
			+ std::to_string(m_config.budgetMinutes) + " minutes in a row";
		m_stopped[addon] = stop.reason;
		return true;
	}

	bool Brake::MarkStopped(const std::string& addon, const std::string& reason)
	{
		return m_stopped.emplace(addon, reason).second;
	}

	std::string Brake::Reason(const std::string& addon) const
	{
		auto it = m_stopped.find(addon);
		return it == m_stopped.end() ? std::string() : it->second;
	}

	void Brake::Reactivate(const std::string& addon)
	{
		m_stopped.erase(addon);
		m_tracks.erase(addon);
	}

	bool WriteLimiter::Allow(const std::string& addon, long long nowMillis)
	{
		if (m_rate == 0)
			return true;
		auto found = m_buckets.find(addon);
		if (found == m_buckets.end())
			found = m_buckets.emplace(addon, Bucket{ static_cast<double>(m_burst), nowMillis }).first;
		Bucket& bucket = found->second;
		if (nowMillis > bucket.last)
			bucket.tokens += static_cast<double>(nowMillis - bucket.last) * m_rate / 1000.0;
		bucket.last = nowMillis;
		if (bucket.tokens > m_burst)
			bucket.tokens = m_burst;
		if (bucket.tokens < 1.0)
			return false;
		bucket.tokens -= 1.0;
		return true;
	}

	std::string BrakeReportJson(const BrakeStop& stop, const std::string& core, const std::string& version, long long unixTime)
	{
		return "{\"format\": \"brake-report/1\", \"component\": \"addon:" + Escape(stop.addon) + "\", \"addon_version\": \"" + Escape(version)
			+ "\", \"core\": \"" + Escape(core) + "\", \"reason\": \"" + Escape(stop.reason) + "\", \"time\": " + std::to_string(unixTime) + "}\n";
	}

	namespace
	{
		const char* const STOP_SUFFIX = ".stop";

		// a file this call creates, never one (or a link) that is there already
		std::FILE* CreateNew(const std::filesystem::path& file)
		{
#ifdef _WIN32
			const int fd = _wopen(file.c_str(), _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY, _S_IREAD | _S_IWRITE);
			std::FILE* out = fd < 0 ? nullptr : _fdopen(fd, "wb");
			if (!out && fd >= 0)
				_close(fd);
#else
			const int fd = open(file.c_str(), O_WRONLY | O_CREAT | O_EXCL, S_IRUSR | S_IWUSR | S_IRGRP);
			std::FILE* out = fd < 0 ? nullptr : fdopen(fd, "wb");
			if (!out && fd >= 0)
				close(fd);
#endif
			return out;
		}

		// an addon id as a file name: nothing that leaves the folder
		bool PlainName(const std::string& id)
		{
			return !id.empty() && id[0] != '.' && id.find_first_of("/\\:") == std::string::npos;
		}
	}

	bool SaveStop(const std::string& dir, const BrakeStop& stop)
	{
		namespace fs = std::filesystem;
		if (!PlainName(stop.addon))
			return false;
		std::error_code ec;
		fs::create_directories(dir, ec);
		const fs::path file = fs::path(dir) / (stop.addon + STOP_SUFFIX);
		fs::path next = file;
		next += ".new";
		fs::remove(next, ec);	// removes a link itself, not what it points to
		std::FILE* out = CreateNew(next);
		if (!out)
			return false;
		const bool written = std::fwrite(stop.reason.data(), 1, stop.reason.size(), out) == stop.reason.size();
		if (std::fclose(out) != 0 || !written)
			return false;
		fs::permissions(next, fs::perms::owner_read | fs::perms::owner_write | fs::perms::group_read, ec);
		fs::rename(next, file, ec);	// replaces the name, also when it was a link
		return !ec;
	}

	bool LoadStops(const std::string& dir, std::vector<BrakeStop>& stops)
	{
		namespace fs = std::filesystem;
		stops.clear();
		std::error_code ec;
		const fs::file_status status = fs::status(dir, ec);
		if (status.type() == fs::file_type::not_found)
			return true;
		if (ec || !fs::is_directory(status))
			return false;
		fs::directory_iterator it(dir, ec), end;
		for (; !ec && it != end; it.increment(ec))
		{
			const fs::path& file = it->path();
			if (file.extension() != STOP_SUFFIX || !PlainName(file.stem().string()))
				continue;
			std::ifstream in(file, std::ios::binary);	// unreadable content: still a stop, without a reason
			stops.push_back({ file.stem().string(), std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) });
		}
		std::sort(stops.begin(), stops.end(), [](const BrakeStop& a, const BrakeStop& b) { return a.addon < b.addon; });
		return !ec;
	}

	bool ClearStop(const std::string& dir, const std::string& addon)
	{
		if (!PlainName(addon))
			return false;
		std::error_code ec;
		std::filesystem::remove(std::filesystem::path(dir) / (addon + STOP_SUFFIX), ec);
		return !ec;
	}
}
