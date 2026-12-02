// SPDX-License-Identifier: MIT
#pragma once

// The addon loader of a game core (docs/integration-server.md): reads the state the panel wrote, reads the manifests of
// the active addons, asks the host to check each package, resolves the load order, and writes the status file the panel
// reads. Everything that touches the game or the file system goes through ILoaderHost.
//
// state.json (written by the panel only), status/<core>.json (written by each core), unpacked/<id>/<version>/ (the package
// unpacked), packages/<id>/<version>.m2addon: see docs/manifest.md.
// A change of state.json after the first load is reported as pending_restart for the addons whose loading would differ;
// nothing is loaded again while the core runs.

#include <map>
#include <set>
#include <string>
#include <vector>

#include <m2mp/addon/host.h>
#include <m2mp/addon/resolve.h>

namespace m2mp::addon
{
	enum { API_LEVEL = 1 };

	class ILoaderHost : public IHost
	{
	public:
		// The addon folder (an absolute path) and the name of this core in status/<core>.json.
		virtual std::string AddonDir() = 0;
		virtual std::string CoreName() = 0;
		// Seconds since 1970 for the status file.
		virtual long long UnixTime() = 0;
		// The interface versions of the host's systems (core.<name> -> x.y.z) that manifests can require.
		virtual std::map<std::string, std::string> HostSystems() = 0;
		// "" when the unpacked folder is exactly what the signed package holds, else the fault. unsignedPackage is set
		// for a development package without a signature.
		virtual std::string CheckIntegrity(const std::string& id, const std::string& version, bool& unsignedPackage) = 0;
		// Whether a path exists (the quest folder of an unpacked addon).
		virtual bool PathExists(const std::string& path) = 0;
		// Writes a file as a whole, through a temporary file and a rename; creates the folder.
		virtual bool WriteFileAtomic(const std::string& path, const std::string& text) = 0;
	};

	struct LoadedAddon
	{
		std::string id;
		std::string version;
		std::vector<std::string> approvedPermissions;
		bool hasQuests = false;
	};

	class Loader
	{
	public:
		explicit Loader(ILoaderHost& host);

		// The first call loads; later calls (state.json changed) only write the status again with pending_restart.
		void Load(const std::string& stateText);
		bool Done() const { return m_done; }
		// Nothing to load (no state.json): mark the loader done so nobody waits for it.
		void MarkDone() { m_done = true; }

		const std::vector<std::string>& Order() const { return m_order; }
		bool IsLoaded(const std::string& id) const { return m_ids.count(id) != 0; }
		const std::vector<LoadedAddon>& Addons() const { return m_addons; }
		// group -> addon ids of the loaded addons that claim it
		const std::map<std::string, std::vector<std::string> >& ClaimedGroups() const { return m_groups; }

		std::string UnpackedDir(const LoadedAddon& addon) const;
		std::string GeneratedDir(int revision) const;

	private:
		void WriteStatus(int revision, const std::map<std::string, StateEntry>& state, const Resolution& now,
			const std::map<std::string, Manifest>& manifests);

		ILoaderHost& m_host;
		bool m_done = false;
		std::vector<std::string> m_order;
		std::set<std::string> m_ids;
		std::vector<LoadedAddon> m_addons;
		std::map<std::string, std::vector<std::string> > m_groups;
		std::set<std::string> m_unsigned;
	};
}
