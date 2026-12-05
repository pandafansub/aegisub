// Copyright (c) 2012, Thomas Goyne <plorkyeran@aegisub.org>
//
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

#ifdef WITH_HUNSPELL
#include "spellchecker_hunspell.h"

#include "compat.h"
#include "dictionary_dirs.h"
#include "format.h"
#include "headless.h"

#include "options.h"

#include <libaegisub/charset_conv.h>
#include <libaegisub/dispatch.h>
#include <libaegisub/fs.h>
#include <libaegisub/io.h>
#include <libaegisub/line_iterator.h>
#include <libaegisub/log.h>
#include <libaegisub/path.h>
#include <libaegisub/make_unique.h>

#include <boost/algorithm/string/trim.hpp>
#include <boost/range/algorithm.hpp>
#include <wx/intl.h>
#include <wx/msgdlg.h>

#undef near
#include <hunspell.hxx>

HunspellSpellChecker::HunspellSpellChecker()
: lang_listener(OPT_SUB("Tool/Spell Checker/Language", &HunspellSpellChecker::OnLanguageChanged, this))
, dict_path_listener(OPT_SUB("Path/Dictionary", &HunspellSpellChecker::OnLanguageChanged, this))
{
	OnLanguageChanged();
}

HunspellSpellChecker::~HunspellSpellChecker() {
}

bool HunspellSpellChecker::CanAddWord(std::string const& word) {
	if (!hunspell) return false;
	try {
		conv->Convert(word);
		return true;
	}
	catch (agi::charset::ConvError const&) {
		return false;
	}
}

bool HunspellSpellChecker::CanRemoveWord(std::string const& word) {
	return !!customWords.count(word);
}

void HunspellSpellChecker::AddWord(std::string const& word) {
	if (!hunspell) return;

	// Add it to the in-memory dictionary
	hunspell->add(conv->Convert(word));

	// Add the word
	if (customWords.insert(word).second)
		WriteUserDictionary();
}

void HunspellSpellChecker::RemoveWord(std::string const& word) {
	if (!hunspell) return;

	// Remove it from the in-memory dictionary
	hunspell->remove(conv->Convert(word));

	auto word_iter = customWords.find(word);
	if (word_iter != customWords.end()) {
		customWords.erase(word_iter);

		WriteUserDictionary();
	}
}

void HunspellSpellChecker::ReadUserDictionary() {
	customWords.clear();

	// Read the old contents of the user's dictionary
	try {
		auto stream = agi::io::Open(userDicPath);
		copy_if(
			++agi::line_iterator<std::string>(*stream), agi::line_iterator<std::string>(),
			inserter(customWords, customWords.end()),
			[](std::string const& str) { return !str.empty(); });
	}
	catch (agi::fs::FileNotFound const&) {
		// Not an error; user dictionary just doesn't exist
	}
}

void HunspellSpellChecker::WriteUserDictionary() {
	// Ensure that the path exists
	agi::fs::CreateDirectory(userDicPath.parent_path());

	// Write the new dictionary
	{
		agi::io::Save writer(userDicPath);
		writer.Get() << customWords.size() << "\n";
		copy(customWords.begin(), customWords.end(), std::ostream_iterator<std::string>(writer.Get(), "\n"));
	}

	// Announce a language change so that any other spellcheckers reload the
	// current dictionary to get the addition/removal
	lang_listener.Block();
	OPT_SET("Tool/Spell Checker/Language")->SetString(OPT_GET("Tool/Spell Checker/Language")->GetString());
	lang_listener.Unblock();
}

bool HunspellSpellChecker::CheckWord(std::string const& word) {
	if (!hunspell) return true;
	try {
		return hunspell->spell(conv->Convert(word));
	}
	catch (agi::charset::ConvError const&) {
		return false;
	}
}

std::vector<std::string> HunspellSpellChecker::GetSuggestions(std::string const& word) {
	std::vector<std::string> suggestions;
	if (!hunspell) return suggestions;

	std::vector<std::string> results;
	try {
		results = hunspell->suggest(conv->Convert(word));
	}
	catch (agi::charset::ConvError const&) {
		return suggestions;
	}

	suggestions.reserve(results.size());
	for (auto const& result : results) {
		try {
			suggestions.push_back(rconv->Convert(result));
		}
		catch (agi::charset::ConvError const&) { }
	}
	return suggestions;
}

std::vector<std::string> HunspellSpellChecker::GetLanguageList() {
	std::vector<std::string> languages;
	boost::set_intersection(DictionaryNames("", ".dic"), DictionaryNames("", ".aff"), back_inserter(languages));
	return languages;
}

namespace {
/// Once per language and session, as there is a spell checker for each text box
void Warn(std::string const& language, wxString const& reason) {
	LOG_W("dictionary") << language << ": " << from_wx(reason);

	static std::set<std::string> warned;
	if (headless::Enabled() || !warned.insert(language).second) return;

	auto folder = config::path->Decode(OPT_GET("Path/Dictionary")->GetString());
	wxString message = fmt_tl("The spell checker dictionary \"%s\" could not be loaded: %s\n\n"
		"Put its .dic and .aff files in %s, or choose another language by right-clicking the subtitle text box.",
		language, reason, folder.string());
	agi::dispatch::Main().Async([=] {
		wxMessageBox(message, _("Spell checker"), wxOK | wxICON_WARNING | wxCENTER);
	});
}

/// For the default language when it is not installed: the interface's or the
/// system's language, or the only dictionary there is
std::string FallbackLanguage(std::vector<std::string> const& available) {
	std::vector<std::string> wanted;
	auto ui = OPT_GET("App/Language")->GetString();
	if (!ui.empty())
		wanted.push_back(ui);
	int system = wxLocale::GetSystemLanguage();
	if (system != wxLANGUAGE_UNKNOWN && system != wxLANGUAGE_DEFAULT)
		wanted.push_back(from_wx(wxLocale::GetLanguageCanonicalName(system)));

	for (auto const& language : wanted) {
		if (boost::find(available, language) != available.end())
			return language;
		auto base = language.substr(0, language.find('_')) + "_";
		for (auto const& candidate : available) {
			if (candidate.compare(0, base.size(), base) == 0)
				return candidate;
		}
	}
	return available.size() == 1 ? available[0] : "";
}

/// Hunspell does not report errors in the files
wxString CheckFiles(agi::fs::path const& aff, agi::fs::path const& dic) {
	try {
		agi::io::Open(aff);
		auto stream = agi::io::Open(dic);
		std::string count;
		std::getline(*stream, count);
		if (count.compare(0, 3, "\xEF\xBB\xBF") == 0)
			count.erase(0, 3);
		boost::trim(count);
		if (count.empty() || count.find_first_not_of("0123456789") != std::string::npos)
			return fmt_tl("%s does not start with the number of words, so it is not a Hunspell dictionary.", dic.filename().string());
	}
	catch (agi::Exception const& e) {
		return to_wx(e.GetMessage());
	}
	return wxString();
}
}

void HunspellSpellChecker::OnLanguageChanged() {
	hunspell.reset();

	auto language = OPT_GET("Tool/Spell Checker/Language")->GetString();
	if (language.empty()) return;

	auto aff_name = language + ".aff", dic_name = language + ".dic";
	auto dir = FindDictionary({aff_name, dic_name});
	if (dir.empty() && OPT_GET("Tool/Spell Checker/Language")->IsDefault()) {
		auto fallback = FallbackLanguage(GetLanguageList());
		LOG_I("dictionary") << language << " is not installed, using " << (fallback.empty() ? "none" : fallback);
		// Loads it, through lang_listener
		if (!fallback.empty())
			OPT_SET("Tool/Spell Checker/Language")->SetString(fallback);
		return;
	}
	if (dir.empty()) {
		wxString folders;
		for (auto const& folder : DictionaryDirs())
			folders += "\n" + to_wx(folder.string());
		Warn(language, fmt_tl("%s and %s were not found in any of these folders:%s", dic_name, aff_name, folders));
		return;
	}
	auto aff = dir/aff_name, dic = dir/dic_name;

	auto error = CheckFiles(aff, dic);
	if (!error.empty()) {
		Warn(language, error);
		return;
	}

	LOG_I("dictionary/file") << dic;

#ifdef _WIN32
	// The prefix makes hunspell assume the paths are UTF-8 and use _wfopen
	hunspell = agi::make_unique<Hunspell>(("\\\\?\\" + aff.string()).c_str(), ("\\\\?\\" + dic.string()).c_str());
#else
	hunspell = agi::make_unique<Hunspell>(aff.string().c_str(), dic.string().c_str());
#endif

	auto encoding = hunspell->get_dict_encoding();
	try {
		conv = agi::make_unique<agi::charset::IconvWrapper>("utf-8", encoding.c_str());
		rconv = agi::make_unique<agi::charset::IconvWrapper>(encoding.c_str(), "utf-8");
	}
	catch (agi::charset::ConvError const&) {
		hunspell.reset();
		Warn(language, fmt_tl("%s uses an unsupported character encoding (%s).", aff_name, encoding));
		return;
	}

	userDicPath = config::path->Decode("?user/dictionaries")/agi::format("user_%s.dic", language);
	ReadUserDictionary();

	for (auto const& word : customWords) {
		try {
			hunspell->add(conv->Convert(word));
		}
		catch (agi::charset::ConvError const&) {
			// Normally this shouldn't happen, but some versions of Aegisub
			// wrote words in the wrong charset
		}
	}
}

#endif // WITH_HUNSPELL
