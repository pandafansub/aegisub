// Permission to use, copy, modify, and distribute this software for any
// purpose with or without fee is hereby granted, provided that the above
// copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
// WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
// MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
// ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
// WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
// ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
// OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
//
// Aegisub Project http://www.aegisub.org/

/// @file backup.cpp
/// @brief Backing up and restoring the user's settings, scripts and other data as a zip file
///
/// The zip holds manifest.json and the files under user/ (relative to ?user)
/// and data/ (relative to ?data).

#include "backup.h"

#include "format.h"
#include "options.h"
#include "version.h"

#include <libaegisub/cajun/elements.h>
#include <libaegisub/cajun/reader.h>
#include <libaegisub/cajun/writer.h>
#include <libaegisub/format_path.h>
#include <libaegisub/fs.h>
#include <libaegisub/io.h>
#include <libaegisub/log.h>
#include <libaegisub/path.h>

#include <algorithm>
#include <boost/filesystem.hpp>
#include <boost/filesystem/fstream.hpp>
#include <memory>
#include <sstream>
#include <wx/datetime.h>
#include <wx/intl.h>
#include <wx/log.h>
#include <wx/wfstream.h>
#include <wx/zipstrm.h>

namespace bfs = boost::filesystem;

namespace {
const int FORMAT_VERSION = 1;
const char *MANIFEST = "manifest.json";
const char *PENDING_DIR = "restore-pending";
const char *PENDING_LIST = "pending.json";

bool restart_requested = false;

const char *CurrentPlatform() {
#if defined(_WIN32)
	return "windows";
#elif defined(__APPLE__)
	return "macos";
#else
	return "linux";
#endif
}

agi::fs::path RootDir(backup::Root root) {
	return config::path->Decode(root == backup::Root::User ? "?user" : "?data");
}

const char *RootPrefix(backup::Root root) {
	return root == backup::Root::User ? "user/" : "data/";
}

/// Files of a path relative to a root: the file itself or every file of the folder
std::vector<agi::fs::path> FilesOf(agi::fs::path const& path) {
	std::vector<agi::fs::path> files;
	boost::system::error_code ec;
	if (bfs::is_regular_file(path, ec))
		files.push_back(path);
	else if (bfs::is_directory(path, ec)) {
		for (bfs::recursive_directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
			if (bfs::is_regular_file(it->status()))
				files.push_back(it->path());
		}
		std::sort(files.begin(), files.end());
	}
	return files;
}

/// Path of the item that holds the files directly in the user folder not
/// claimed by another item
const char *ROOT_FILES = "*";

/// Files directly in the user folder that no other item backs up
std::vector<agi::fs::path> RootFiles(agi::fs::path const& root) {
	std::vector<agi::fs::path> files;
	boost::system::error_code ec;
	for (bfs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
		if (!bfs::is_regular_file(it->status())) continue;
		auto name = it->path().filename().string();
		// Write tests, and backups saved there
		if (name.compare(0, 20, ".aegisub-write-test-") == 0 || agi::fs::HasExtension(name, "zip") ||
			agi::fs::HasExtension(name, "tmp"))
			continue;

		bool claimed = false;
		for (auto const& item : backup::Items()) {
			if (item.root != backup::Root::User) continue;
			for (auto const& path : item.paths)
				claimed = claimed || path == name;
		}
		if (!claimed)
			files.push_back(it->path());
	}
	std::sort(files.begin(), files.end());
	return files;
}

/// Files of one of an item's paths
std::vector<agi::fs::path> ItemFiles(backup::Item const& item, std::string const& path) {
	auto root = config::path->Decode(item.root == backup::Root::User ? "?user" : "?data");
	if (path == ROOT_FILES)
		return RootFiles(root);
	return FilesOf(root/path);
}

/// Can files be created in this folder (or in the closest folder that exists)?
bool Writable(agi::fs::path dir) {
	boost::system::error_code ec;
	while (!dir.empty() && !bfs::exists(dir, ec))
		dir = dir.parent_path();
	if (dir.empty() || !bfs::is_directory(dir, ec))
		return false;

	auto test = bfs::unique_path(dir/".aegisub-write-test-%%%%%%%%", ec);
	if (ec) return false;
	bool ok;
	{
		bfs::ofstream file(test);
		ok = file.good();
	}
	bfs::remove(test, ec);
	return ok;
}

/// Is a name from a zip safe to extract (no absolute path, no "..")?
bool SafeName(std::string const& name) {
	if (name.empty() || name[0] == '/' || name.find('\\') != std::string::npos || name.find(':') != std::string::npos)
		return false;
	std::istringstream parts(name);
	std::string part;
	while (std::getline(parts, part, '/')) {
		if (part == "..")
			return false;
	}
	return true;
}

/// The item a file of the zip belongs to, and its path relative to the root
backup::Item const *ItemOf(std::string const& name, std::string *relative) {
	for (auto const& item : backup::Items()) {
		std::string prefix = RootPrefix(item.root);
		if (name.compare(0, prefix.size(), prefix) != 0) continue;
		std::string rel = name.substr(prefix.size());
		for (auto const& path : item.paths) {
			bool match = path == ROOT_FILES
				? rel.find('/') == std::string::npos
				: rel == path || rel.compare(0, path.size() + 1, path + "/") == 0;
			if (match) {
				*relative = rel;
				return &item;
			}
		}
	}
	return nullptr;
}

std::string ReadEntry(wxZipInputStream &zip) {
	std::string data;
	char buffer[64 * 1024];
	while (true) {
		zip.Read(buffer, sizeof(buffer));
		size_t read = zip.LastRead();
		if (!read) break;
		data.append(buffer, read);
	}
	return data;
}

void WriteFile(agi::fs::path const& dest, std::string const& data) {
	agi::fs::CreateDirectory(dest.parent_path());
	agi::io::Save file(dest, true);
	file.Get().write(data.data(), data.size());
}

/// Callers create a wxLogNull: wx would otherwise show its own error messages
/// for files that are not zips, before ours
std::unique_ptr<wxZipInputStream> OpenZip(agi::fs::path const& zip, std::unique_ptr<wxFFileInputStream> &file) {
	file.reset(new wxFFileInputStream(zip.wstring()));
	if (!file->IsOk())
		throw backup::BackupError(_("The file could not be opened.").utf8_str().data());
	std::unique_ptr<wxZipInputStream> stream(new wxZipInputStream(*file, wxConvUTF8));
	if (!stream->IsOk())
		throw backup::BackupError(_("The file is not a zip file.").utf8_str().data());
	return stream;
}

agi::fs::path PendingDir(agi::fs::path const& user_dir) {
	return user_dir/PENDING_DIR;
}
}

namespace backup {
wxString Item::Name() const {
	if (id == "config") return _("Preferences");
	if (id == "hotkeys") return _("Hotkeys");
	if (id == "menus") return _("Menus");
	if (id == "catalogs") return _("Style catalogs");
	if (id == "automation") return _("Automation scripts and modules");
	if (id == "script_config") return _("Script settings (DependencyControl)");
	if (id == "dictionaries") return _("Dictionaries and added words");
	if (id == "history") return _("Recent files and histories");
	if (id == "autosave") return _("Autosaves and recovered files");
	if (id == "root_files") return _("Other files in the user folder");
	if (id == "data_automation") return _("Automation scripts");
	if (id == "data_dictionaries") return _("Dictionaries");
	return wxString::FromUTF8(id.c_str());
}

std::vector<Item> const& Items() {
	static std::vector<Item> items = [] {
		std::vector<Item> list = {
			{"config", Root::User, {"config.json"}, true, true, false},
			{"hotkeys", Root::User, {"hotkey.json"}, true, true, false},
			{"menus", Root::User, {"menu.json"}, true, true, false},
			{"catalogs", Root::User, {"catalog"}, true, false, false},
			{"automation", Root::User, {"automation"}, true, false, false},
			{"script_config", Root::User, {"config", "DependencyControl.json"}, true, false, false},
			{"dictionaries", Root::User, {"dictionaries"}, true, false, false},
			{"history", Root::User, {"mru.json", "shift_history.json"}, false, true, false},
			{"autosave", Root::User, {"autosave", "autoback", "recovered"}, false, false, false},
			// Must come after every other user folder item, which claim their own files
			{"root_files", Root::User, {ROOT_FILES}, true, false, false},
			{"data_automation", Root::Data, {"automation/autoload", "automation/include"}, false, false, true},
			{"data_dictionaries", Root::Data, {"dictionaries"}, false, false, true},
		};
		if (IsPortable()) {
			list.erase(std::remove_if(list.begin(), list.end(),
				[](Item const& item) { return item.root == Root::Data; }), list.end());
		}
		return list;
	}();
	return items;
}

bool IsPortable() {
	boost::system::error_code ec;
	auto user = config::path->Decode("?user"), data = config::path->Decode("?data");
	return user == data || bfs::equivalent(user, data, ec);
}

ItemSize SizeOf(Item const& item) {
	ItemSize size;
	for (auto const& path : item.paths) {
		for (auto const& file : ItemFiles(item, path)) {
			boost::system::error_code ec;
			auto bytes = bfs::file_size(file, ec);
			if (ec) continue;
			++size.files;
			size.bytes += bytes;
		}
	}
	return size;
}

bool Create(agi::fs::path const& zip, std::vector<Item const *> const& items,
	std::function<bool (size_t, size_t)> const& progress)
{
	struct File {
		agi::fs::path source;
		std::string name;
	};
	std::vector<File> files;
	json::Array ids;
	for (auto item : items) {
		auto root = RootDir(item->root);
		for (auto const& path : item->paths) {
			for (auto const& file : ItemFiles(*item, path))
				files.push_back({file, RootPrefix(item->root) + file.lexically_relative(root).generic_string()});
		}
		ids.push_back(item->id);
	}

	json::Object manifest;
	manifest["format"] = (json::Integer)FORMAT_VERSION;
	manifest["application"] = std::string("Aegisub");
	manifest["version"] = std::string(GetAegisubLongVersionString());
	manifest["platform"] = std::string(CurrentPlatform());
	manifest["created"] = std::string(wxDateTime::Now().FormatISOCombined(' ').utf8_str());
	manifest["items"] = std::move(ids);
	std::ostringstream manifest_text;
	agi::JsonWriter::Write(manifest, manifest_text);

	agi::fs::CreateDirectory(zip.parent_path());
	auto tmp = zip;
	tmp += ".tmp";
	bool cancelled = false;
	{
		wxFFileOutputStream out(tmp.wstring());
		if (!out.IsOk())
			throw BackupError(fmt_tl("Could not write %s.", zip).utf8_str().data());
		wxZipOutputStream stream(out, -1, wxConvUTF8);

		auto text = manifest_text.str();
		stream.PutNextEntry(MANIFEST);
		stream.Write(text.data(), text.size());

		for (size_t i = 0; i < files.size(); ++i) {
			if (progress && !progress(i, files.size())) {
				cancelled = true;
				break;
			}
			wxFFileInputStream in(files[i].source.wstring());
			if (!in.IsOk()) {
				LOG_W("backup") << "Could not read " << files[i].source;
				continue;
			}
			stream.PutNextEntry(wxString::FromUTF8(files[i].name.c_str()));
			stream.Write(in);
		}

		if (!stream.Close() || !out.Close()) {
			agi::fs::Remove(tmp);
			throw BackupError(fmt_tl("Could not write %s.", zip).utf8_str().data());
		}
	}

	if (cancelled) {
		agi::fs::Remove(tmp);
		return false;
	}
	if (progress) progress(files.size(), files.size());
	agi::fs::Rename(tmp, zip);
	return true;
}

ArchiveInfo Inspect(agi::fs::path const& zip) {
	wxLogNull no_wx_errors;
	std::unique_ptr<wxFFileInputStream> file;
	auto stream = OpenZip(zip, file);

	ArchiveInfo info;
	bool has_manifest = false;
	std::vector<ArchiveItem> found;

	while (std::unique_ptr<wxZipEntry> entry{stream->GetNextEntry()}) {
		if (entry->IsDir()) continue;
		std::string name(entry->GetName(wxPATH_UNIX).utf8_str());
		if (!SafeName(name))
			throw BackupError(_("The backup contains invalid file names.").utf8_str().data());

		if (name == MANIFEST) {
			has_manifest = true;
			json::UnknownElement root;
			try {
				std::istringstream text(ReadEntry(*stream));
				json::Reader::Read(root, text);
				json::Object const& manifest = root;
				json::Integer format = manifest.at("format");
				if (format > FORMAT_VERSION)
					throw BackupError(_("The backup was made by a newer version of Aegisub.").utf8_str().data());
				info.version = static_cast<json::String const&>(manifest.at("version"));
				info.platform = static_cast<json::String const&>(manifest.at("platform"));
				info.created = static_cast<json::String const&>(manifest.at("created"));
			}
			catch (BackupError const&) {
				throw;
			}
			catch (...) {
				throw BackupError(_("The backup's description (manifest.json) is invalid.").utf8_str().data());
			}
			continue;
		}

		std::string rel;
		auto item = ItemOf(name, &rel);
		if (!item) continue;

		auto it = std::find_if(found.begin(), found.end(), [&](ArchiveItem const& a) { return a.item == item; });
		if (it == found.end()) {
			found.push_back(ArchiveItem{item});
			it = found.end() - 1;
		}
		++it->files;
		if (entry->GetSize() > 0)
			it->bytes += entry->GetSize();
	}

	if (!stream->Eof() && stream->GetLastError() != wxSTREAM_NO_ERROR)
		throw BackupError(_("The zip file is damaged.").utf8_str().data());
	if (!has_manifest)
		throw BackupError(_("The file is not an Aegisub backup (manifest.json is missing).").utf8_str().data());
	if (found.empty())
		throw BackupError(_("The backup has nothing that can be restored here.").utf8_str().data());

	info.same_platform = info.platform == CurrentPlatform();

	auto user = RootDir(Root::User);
	bool user_writable = Writable(user);
	for (auto& item : found) {
		if (item.item->root == Root::User) {
			item.destination = user;
			item.writable = user_writable;
			continue;
		}

		// Installation folder: fall back to the user folder, which Aegisub
		// also reads scripts and dictionaries from
		item.destination = RootDir(Root::Data);
		bool writable = true;
		for (auto const& path : item.item->paths)
			writable = writable && Writable(item.destination/path);
		if (!writable) {
			item.destination = user;
			item.fallback = true;
			item.writable = user_writable;
		}
	}

	// Keep the order of Items()
	for (auto const& item : Items()) {
		for (auto const& a : found) {
			if (a.item == &item)
				info.items.push_back(a);
		}
	}
	return info;
}

size_t Restore(agi::fs::path const& zip, ArchiveInfo const& info,
	std::vector<std::string> const& ids, bool overwrite)
{
	auto user = RootDir(Root::User);
	auto pending_dir = PendingDir(user);
	boost::system::error_code ec;
	bfs::remove_all(pending_dir, ec);

	wxLogNull no_wx_errors;
	std::unique_ptr<wxFFileInputStream> file;
	auto stream = OpenZip(zip, file);

	json::Array pending;
	std::vector<std::string> failed;

	while (std::unique_ptr<wxZipEntry> entry{stream->GetNextEntry()}) {
		if (entry->IsDir()) continue;
		std::string name(entry->GetName(wxPATH_UNIX).utf8_str());
		if (!SafeName(name)) continue;

		std::string rel;
		auto item = ItemOf(name, &rel);
		if (!item || std::find(ids.begin(), ids.end(), item->id) == ids.end()) continue;

		auto target = std::find_if(info.items.begin(), info.items.end(),
			[&](ArchiveItem const& a) { return a.item == item; });
		if (target == info.items.end() || !target->writable) continue;

		agi::fs::path dest = target->destination/agi::fs::path(rel);
		if ((!overwrite || item->merge_only) && bfs::exists(dest, ec))
			continue;

		try {
			auto data = ReadEntry(*stream);
			if (item->needs_restart) {
				auto staged = pending_dir/"files"/std::to_string(pending.size());
				WriteFile(staged, data);
				json::Array op;
				op.push_back(staged.string());
				op.push_back(dest.string());
				pending.push_back(std::move(op));
			}
			else
				WriteFile(dest, data);
		}
		catch (agi::Exception const& e) {
			LOG_E("backup") << "Could not restore " << dest << ": " << e.GetMessage();
			failed.push_back(dest.string());
		}
	}

	if (!pending.empty()) {
		agi::io::Save list(pending_dir/PENDING_LIST);
		agi::JsonWriter::Write(pending, list.Get());
	}

	if (!failed.empty()) {
		std::string message(_("These files could not be restored:").utf8_str());
		for (size_t i = 0; i < failed.size() && i < 10; ++i)
			message += "\n" + failed[i];
		if (failed.size() > 10)
			message += "\n...";
		throw BackupError(message);
	}
	return pending.size();
}

bool HasPending() {
	return agi::fs::FileExists(PendingDir(RootDir(Root::User))/PENDING_LIST);
}

void ApplyPending(agi::fs::path const& user_dir) {
	auto dir = PendingDir(user_dir);
	auto list = dir/PENDING_LIST;
	if (!agi::fs::FileExists(list)) return;

	try {
		json::UnknownElement root;
		json::Reader::Read(root, *agi::io::Open(list));
		json::Array const& ops = root;
		for (json::Array const& op : ops) {
			agi::fs::path from = static_cast<json::String const&>(op.at(0));
			agi::fs::path to = static_cast<json::String const&>(op.at(1));
			try {
				agi::fs::Copy(from, to);
				LOG_I("backup") << "Restored " << to;
			}
			catch (agi::Exception const& e) {
				LOG_E("backup") << "Could not restore " << to << ": " << e.GetMessage();
			}
		}
	}
	catch (std::exception const& e) {
		LOG_E("backup") << "Invalid pending restore: " << e.what();
	}
	catch (agi::Exception const& e) {
		LOG_E("backup") << "Invalid pending restore: " << e.GetMessage();
	}

	boost::system::error_code ec;
	bfs::remove_all(dir, ec);
}

void RequestRestart(bool restart) {
	restart_requested = restart;
}

bool RestartRequested() {
	return restart_requested;
}
}
