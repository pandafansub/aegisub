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

/// @file backup.h
/// @brief Backing up and restoring the user's settings, scripts and other data as a zip file

#pragma once

#include <libaegisub/exception.h>
#include <libaegisub/fs_fwd.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <wx/string.h>

namespace backup {
DEFINE_EXCEPTION(BackupError, agi::Exception);

/// Folder an item's files are relative to
enum class Root {
	User, ///< ?user: settings and the user's own files
	Data  ///< ?data: the installation folder
};

/// Something that can be backed up
struct Item {
	std::string id;
	Root root;
	std::vector<std::string> paths; ///< Files or folders relative to the root
	bool default_selected;
	/// Aegisub keeps it in memory and writes it on exit, so restoring it takes
	/// effect only when Aegisub is restarted
	bool needs_restart;
	/// Never overwrite existing files when restoring (installation folder)
	bool merge_only;

	wxString Name() const;
};

/// All items; installation folder items are left out when it is the user folder (portable)
std::vector<Item> const& Items();

/// Are ?user and ?data the same folder?
bool IsPortable();

/// Total size and number of files of an item
struct ItemSize {
	size_t files = 0;
	uintmax_t bytes = 0;
};
ItemSize SizeOf(Item const& item);

/// Write the given items to a zip file
/// @param progress Called with (files done, total files); returns false to cancel
/// @return false if cancelled
bool Create(agi::fs::path const& zip, std::vector<Item const *> const& items,
	std::function<bool (size_t, size_t)> const& progress = nullptr);

/// An item found in a backup, and where it would be restored
struct ArchiveItem {
	Item const *item;
	size_t files = 0;
	uintmax_t bytes = 0;
	agi::fs::path destination; ///< Folder the item's paths are restored relative to
	bool fallback = false;     ///< Installation folder item going to the user folder
	bool writable = true;      ///< Can the destination be written to?
};

/// What a backup contains
struct ArchiveInfo {
	std::string version;
	std::string platform;
	std::string created;
	bool same_platform = true;
	std::vector<ArchiveItem> items;
};

/// Check that a file is a backup that can be restored here
/// @throws BackupError with the reason it cannot
ArchiveInfo Inspect(agi::fs::path const& zip);

/// Restore the given items of a backup inspected with Inspect
///
/// Files Aegisub keeps in memory are applied when it exits (or, if it does
/// not exit normally, when it next starts), the others immediately.
/// @param overwrite Replace existing files (except for merge-only items)
/// @return Number of files left to apply on exit
size_t Restore(agi::fs::path const& zip, ArchiveInfo const& info,
	std::vector<std::string> const& ids, bool overwrite);

/// Is a restore waiting to be applied?
bool HasPending();

/// Apply a pending restore found in the given user folder
void ApplyPending(agi::fs::path const& user_dir);

/// Ask for Aegisub to be started again once it has exited
void RequestRestart(bool restart);
bool RestartRequested();
}
