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

/// @file dialog_backup.cpp
/// @brief Tools > Back Up Settings and Tools > Restore Backup

#include "backup.h"

#include "command/command.h"
#include "compat.h"
#include "format.h"
#include "include/aegisub/context.h"
#include "main.h"
#include "options.h"
#include "utils.h"

#include <libaegisub/format_path.h>
#include <libaegisub/fs.h>
#include <libaegisub/path.h>

#include <algorithm>
#include <wx/button.h>
#include <wx/checkbox.h>
#include <wx/datetime.h>
#include <wx/dialog.h>
#include <wx/filename.h>
#include <wx/msgdlg.h>
#include <wx/progdlg.h>
#include <wx/sizer.h>
#include <wx/statbox.h>
#include <wx/stattext.h>
#include <wx/stdpaths.h>
#include <wx/textctrl.h>

namespace {
wxString FormatSize(uintmax_t bytes) {
	if (bytes < 1024)
		return fmt_tl("%d B", (int)bytes);
	if (bytes < 1024 * 1024)
		return fmt_tl("%.1f KB", bytes / 1024.0);
	if (bytes < 1024ull * 1024 * 1024)
		return fmt_tl("%.1f MB", bytes / (1024.0 * 1024));
	return fmt_tl("%.1f GB", bytes / (1024.0 * 1024 * 1024));
}

wxString FilesAndSize(size_t files, uintmax_t bytes) {
	if (!files)
		return _("empty");
	return fmt_plural(files, "%d file, %s", "%d files, %s", (int)files, FormatSize(bytes));
}

class DialogBackup final : public wxDialog {
	struct Row {
		backup::Item const *item;
		wxCheckBox *check;
		backup::ItemSize size;
	};
	std::vector<Row> rows;
	wxTextCtrl *destination;
	wxStaticText *total;

	void UpdateTotal() {
		uintmax_t bytes = 0;
		for (auto const& row : rows) {
			if (row.check->GetValue())
				bytes += row.size.bytes;
		}
		total->SetLabel(fmt_tl("Total: %s", FormatSize(bytes)));
	}

	void Browse() {
		wxFileName current(destination->GetValue());
		wxString path = wxFileSelector(_("Save backup as"), current.GetPath(), current.GetFullName(),
			"zip", _("Zip files (*.zip)") + "|*.zip", wxFD_SAVE | wxFD_OVERWRITE_PROMPT, this);
		if (!path.empty())
			destination->SetValue(path);
	}

	void CreateBackup() {
		std::vector<backup::Item const *> items;
		for (auto const& row : rows) {
			if (row.check->GetValue())
				items.push_back(row.item);
		}
		if (items.empty()) {
			wxMessageBox(_("Select at least one item to back up."), _("Backup"), wxOK | wxICON_INFORMATION, this);
			return;
		}

		wxString value = destination->GetValue();
		if (!value.Lower().EndsWith(".zip"))
			value += ".zip";
		agi::fs::path zip(value.wx_str());
		if (!zip.is_absolute()) {
			wxMessageBox(_("Choose where to save the backup."), _("Backup"), wxOK | wxICON_INFORMATION, this);
			return;
		}

		wxProgressDialog progress(_("Backup"), _("Creating backup..."), 100, this,
			wxPD_APP_MODAL | wxPD_CAN_ABORT | wxPD_AUTO_HIDE);
		try {
			bool done = backup::Create(zip, items, [&](size_t done, size_t total) {
				return progress.Update(total ? (int)(done * 100 / total) : 100);
			});
			progress.Hide();
			if (!done) return;
		}
		catch (agi::Exception const& e) {
			progress.Hide();
			wxMessageBox(to_wx(e.GetMessage()), _("Backup failed"), wxOK | wxICON_ERROR, this);
			return;
		}

		OPT_SET("Path/Last/Backup")->SetString(zip.parent_path().string());
		wxMessageBox(fmt_tl("Backup saved to:\n%s", zip), _("Backup"), wxOK | wxICON_INFORMATION, this);
		EndModal(wxID_OK);
	}

	wxSizer *Column(wxString const& title, backup::Root root) {
		auto box = new wxStaticBoxSizer(wxVERTICAL, this, title);
		for (auto const& item : backup::Items()) {
			if (item.root != root) continue;
			auto size = backup::SizeOf(item);
			auto check = new wxCheckBox(box->GetStaticBox(), -1,
				fmt_wx("%s (%s)", item.Name(), FilesAndSize(size.files, size.bytes)));
			check->SetValue(item.default_selected && size.files > 0);
			check->Enable(size.files > 0);
			check->Bind(wxEVT_CHECKBOX, [=](wxCommandEvent&) { UpdateTotal(); });
			box->Add(check, wxSizerFlags().Border(wxALL, 3));
			rows.push_back({&item, check, size});
		}
		return box;
	}

public:
	DialogBackup(wxWindow *parent)
	: wxDialog(parent, -1, _("Back Up Settings"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE | wxRESIZE_BORDER)
	{
		auto columns = new wxBoxSizer(wxHORIZONTAL);
		columns->Add(Column(_("User data"), backup::Root::User), wxSizerFlags(1).Expand().Border(wxRIGHT));
		if (!backup::IsPortable()) {
			auto data = Column(_("Installation folder"), backup::Root::Data);
			auto note = new wxStaticText(static_cast<wxStaticBoxSizer *>(data)->GetStaticBox(), -1, _("Restoring these only adds files\nthat are missing."));
			data->Add(note, wxSizerFlags().Border(wxALL, 3));
			columns->Add(data, wxSizerFlags(1).Expand());
		}

		auto dir = OPT_GET("Path/Last/Backup")->GetString();
		agi::fs::path initial = dir.empty()
			? agi::fs::path(wxStandardPaths::Get().GetDocumentsDir().wx_str())
			: agi::fs::path(dir);
		initial /= agi::fs::path((wxDateTime::Now().Format("aegisub-backup-%Y-%m-%d.zip")).wx_str());

		auto file_sizer = new wxBoxSizer(wxHORIZONTAL);
		file_sizer->Add(new wxStaticText(this, -1, _("File:")), wxSizerFlags().Center().Border(wxRIGHT));
		destination = new wxTextCtrl(this, -1, initial.wstring(), wxDefaultPosition, wxSize(360, -1));
		file_sizer->Add(destination, wxSizerFlags(1).Center());
		auto browse = new wxButton(this, -1, _("&Browse..."));
		browse->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { Browse(); });
		file_sizer->Add(browse, wxSizerFlags().Center().Border(wxLEFT));

		total = new wxStaticText(this, -1, wxString());

		auto select_all = new wxButton(this, -1, _("Select &all"));
		select_all->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) {
			for (auto const& row : rows) {
				if (row.check->IsEnabled())
					row.check->SetValue(true);
			}
			UpdateTotal();
		});
		auto create = new wxButton(this, wxID_OK, _("&Create backup"));
		create->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { CreateBackup(); });
		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		buttons->Add(select_all);
		buttons->AddStretchSpacer();
		buttons->Add(create, wxSizerFlags().Border(wxRIGHT));
		buttons->Add(new wxButton(this, wxID_CANCEL, _("Close")));

		auto main = new wxBoxSizer(wxVERTICAL);
		main->Add(columns, wxSizerFlags(1).Expand().Border());
		main->Add(file_sizer, wxSizerFlags().Expand().Border(wxLEFT | wxRIGHT));
		main->Add(total, wxSizerFlags().Border());
		main->Add(buttons, wxSizerFlags().Expand().Border());
		SetSizerAndFit(main);
		CenterOnParent();

		create->SetDefault();
		UpdateTotal();
	}
};

class DialogRestore final : public wxDialog {
	struct Row {
		backup::ArchiveItem const *item;
		wxCheckBox *check;
	};

	agi::Context *c;
	agi::fs::path zip;
	backup::ArchiveInfo info;
	std::vector<Row> rows;
	wxCheckBox *overwrite;
	wxCheckBox *save_current;
	bool restart = false;

	std::vector<std::string> SelectedIds() const {
		std::vector<std::string> ids;
		for (auto const& row : rows) {
			if (row.check->GetValue())
				ids.push_back(row.item->item->id);
		}
		return ids;
	}

	/// Back up what the restore is about to replace
	bool SaveCurrent(std::vector<std::string> const& ids) {
		std::vector<backup::Item const *> items;
		for (auto const& item : backup::Items()) {
			if (std::find(ids.begin(), ids.end(), item.id) != ids.end())
				items.push_back(&item);
		}
		auto path = config::path->Decode("?user/backups") /
			agi::fs::path(wxDateTime::Now().Format("before-restore-%Y-%m-%d-%H%M%S.zip").wx_str());
		try {
			backup::Create(path, items);
			return true;
		}
		catch (agi::Exception const& e) {
			return wxMessageBox(fmt_tl("The current data could not be saved:\n%s\n\nRestore anyway?", to_wx(e.GetMessage())),
				_("Restore"), wxYES_NO | wxICON_WARNING, this) == wxYES;
		}
	}

	void DoRestore(bool restart_after) {
		auto ids = SelectedIds();
		if (ids.empty()) {
			wxMessageBox(_("Select at least one item to restore."), _("Restore"), wxOK | wxICON_INFORMATION, this);
			return;
		}
		if (save_current->GetValue() && !SaveCurrent(ids))
			return;

		size_t deferred = 0;
		try {
			deferred = backup::Restore(zip, info, ids, overwrite->GetValue());
		}
		catch (agi::Exception const& e) {
			wxMessageBox(to_wx(e.GetMessage()), _("Restore"), wxOK | wxICON_ERROR, this);
		}

		EndModal(wxID_OK);

		// Closing Aegisub is left to ShowRestoreDialog, once this dialog is gone
		restart = restart_after;
		if (restart)
			return;

		if (std::find(ids.begin(), ids.end(), "automation") != ids.end() ||
			std::find(ids.begin(), ids.end(), "data_automation") != ids.end())
			cmd::call("am/reload/autoload", c);

		if (deferred)
			wxMessageBox(_("The backup was restored. Preferences, hotkeys, menus and histories take effect when Aegisub is restarted."),
				_("Restore"), wxOK | wxICON_INFORMATION);
		else
			wxMessageBox(_("The backup was restored."), _("Restore"), wxOK | wxICON_INFORMATION);
	}

public:
	bool RestartRequested() const { return restart; }

	DialogRestore(agi::Context *c, agi::fs::path const& zip, backup::ArchiveInfo info)
	: wxDialog(c->parent, -1, _("Restore Backup"))
	, c(c)
	, zip(zip)
	, info(std::move(info))
	{
		auto main = new wxBoxSizer(wxVERTICAL);
		main->Add(new wxStaticText(this, -1, fmt_tl("Backup: %s", zip.filename())), wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP));
		main->Add(new wxStaticText(this, -1, fmt_tl("Created %s by Aegisub %s on %s",
			to_wx(this->info.created), to_wx(this->info.version), to_wx(this->info.platform))), wxSizerFlags().Border(wxLEFT | wxRIGHT));
		if (!this->info.same_platform) {
			auto warning = new wxStaticText(this, -1, _("This backup was made on another operating system: folder paths in the preferences may not exist here."));
			warning->Wrap(480);
			main->Add(warning, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP));
		}

		auto box = new wxStaticBoxSizer(wxVERTICAL, this, _("Items in the backup"));
		bool any_restart = false;
		for (auto const& item : this->info.items) {
			wxString label = fmt_wx("%s (%s)", item.item->Name(), FilesAndSize(item.files, item.bytes));
			if (!item.writable)
				label += _(" - cannot be written here");
			else if (item.fallback)
				label += _(" - goes to the user folder");
			else if (item.item->needs_restart)
				label += _(" - needs a restart");
			any_restart = any_restart || item.item->needs_restart;

			auto check = new wxCheckBox(box->GetStaticBox(), -1, label);
			check->SetValue(item.writable);
			check->Enable(item.writable);
			box->Add(check, wxSizerFlags().Border(wxALL, 3));
			rows.push_back({&item, check});
		}
		main->Add(box, wxSizerFlags(1).Expand().Border());

		overwrite = new wxCheckBox(this, -1, _("&Overwrite existing files (installation folder items only add missing files)"));
		overwrite->SetValue(true);
		main->Add(overwrite, wxSizerFlags().Border(wxLEFT | wxRIGHT));
		save_current = new wxCheckBox(this, -1, _("&Save a copy of the current data first (in the backups folder of the user folder)"));
		save_current->SetValue(true);
		main->Add(save_current, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP));

		if (any_restart) {
			auto note = new wxStaticText(this, -1, _("Items that need a restart are applied when Aegisub is closed."));
			note->Wrap(480);
			main->Add(note, wxSizerFlags().Border(wxLEFT | wxRIGHT | wxTOP));
		}

		auto restore = new wxButton(this, wxID_OK, _("&Restore"));
		restore->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { DoRestore(false); });
		auto restore_restart = new wxButton(this, -1, _("Restore and res&tart"));
		restore_restart->Bind(wxEVT_BUTTON, [=](wxCommandEvent&) { DoRestore(true); });
		auto buttons = new wxBoxSizer(wxHORIZONTAL);
		buttons->AddStretchSpacer();
		buttons->Add(restore, wxSizerFlags().Border(wxRIGHT));
		buttons->Add(restore_restart, wxSizerFlags().Border(wxRIGHT));
		buttons->Add(new wxButton(this, wxID_CANCEL, _("Cancel")));
		main->Add(buttons, wxSizerFlags().Expand().Border());

		SetSizerAndFit(main);
		CenterOnParent();
		restore->SetDefault();
	}
};
}

void ShowBackupDialog(agi::Context *c) {
	DialogBackup(c->parent).ShowModal();
}

void ShowRestoreDialog(agi::Context *c) {
	auto zip = OpenFileSelector(_("Open backup"), "Path/Last/Backup", "", "zip",
		from_wx(_("Zip files (*.zip)") + "|*.zip"), c->parent);
	if (zip.empty()) return;

	// Check the file before offering to restore it
	backup::ArchiveInfo info;
	try {
		info = backup::Inspect(zip);
	}
	catch (agi::Exception const& e) {
		wxMessageBox(fmt_tl("This file cannot be restored:\n%s", to_wx(e.GetMessage())), _("Restore Backup"), wxOK | wxICON_ERROR, c->parent);
		return;
	}

	bool restart;
	{
		DialogRestore dialog(c, zip, std::move(info));
		dialog.ShowModal();
		restart = dialog.RestartRequested();
	}
	if (!restart) return;

	backup::RequestRestart(true);
	if (!wxGetApp().CloseAll()) {
		backup::RequestRestart(false);
		wxMessageBox(_("Aegisub was not closed. The rest of the backup will be applied when you close it."),
			_("Restore Backup"), wxOK | wxICON_INFORMATION);
	}
}
