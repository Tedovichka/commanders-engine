/*
**	Command & Conquer Generals Zero Hour(tm)
**	Copyright 2026 TheSuperHackers
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// TheSuperHackers @feature tedovichka 22/12/2026 Edits of the INI files as the engine reads them. A mod that is the data
// of another game with changes for this engine (C&C Generals on Zero Hour) ships its edits, not the files it edits: the
// files are the player's own, the edits are the mod's. A header of its own, without the engine, for the unit tests
// (Tests/Google/Core/GameEngine/Common/INIEditsTest.cpp).
//
// A file of edits (mod.ini: Edits = <file in the mod folder>) has sections and edits, one a line; ';' starts a comment:
//
//   [Data\INI\Weapon.ini]                         the edits below apply to this file; '*' in its last part matches any
//   [Data\INI\Object\*.ini | Object AmericaTank*] text: here only inside the blocks of the top level whose first line,
//                                                 with its white space as single spaces, is this ('*' at the end: starts so)
//   replace FLESHY_SNIPER => SNIPER               every whole word FLESHY_SNIPER of a line becomes SNIPER
//   replace AIRFIELD => FS_AIRFIELD when KindOf   the same, only in the lines that have each word after "when"
//   delete Armor SNIPER                           a line that has each of these whole words goes
//   append KindOf AIRFIELD => FS_AIRFIELD         a line that has each of the words on the left gets the words on the
//                                                 right at its end (before its comment), unless it has them already
//   insert ZH_Field = 1                           a line after the first line of each block of the section, indented
//                                                 two spaces more than it, and more by the spaces after "insert "
//
// Words compare without case, as the INI reader compares names; a word is a run of letters, digits and '_'. The text
// of a line after its ';' is never matched nor changed. The edits apply in the order of the file. Every file the
// engine reads goes through them, the same way on every machine, so the checksum of the data covers the edited text.

#pragma once

#include <string>
#include <unordered_map>
#include <vector>

class IniEdits
{
public:
	enum Op { OP_REPLACE, OP_DELETE, OP_APPEND, OP_INSERT };

	struct Edit
	{
		Op op;
		std::vector<std::string> words;	///< the words a line must have (replace: the one word replaced)
		std::string text;								///< replace: the words put instead; append: the words added; insert: the line
		std::vector<std::string> when;	///< replace: the words a line must have too
		int sourceLine;
		mutable int uses;								///< lines this edit changed, over all files
	};

	struct Section
	{
		std::string files;		///< a path as a key (lower case, '\\'), '*' in its last part
		std::string block;		///< the first line of the blocks (collapsed, lower case), '*' at its end; empty: the file
		std::vector<Edit> edits;
		int sourceLine;
	};

	/// Reads a file of edits and adds its sections. A line that does not read goes to errors, as "<line>: <why>".
	void parse(const std::string& text, std::vector<std::string>& errors)
	{
		int lineNum = 0;
		size_t at = 0;
		Section* section = nullptr;
		while (at < text.size())
		{
			size_t end = text.find('\n', at);
			if (end == std::string::npos)
				end = text.size();
			std::string line = withoutComment(text.substr(at, end - at));
			at = end + 1;
			++lineNum;
			line = trimmed(line);
			if (line.empty())
				continue;
			if (line[0] == '[')
			{
				if (line[line.size() - 1] != ']')
				{
					errors.push_back(std::to_string(lineNum) + ": a section without its ']'");
					section = nullptr;
					continue;
				}
				std::string inside = line.substr(1, line.size() - 2);
				std::string block;
				const size_t bar = inside.find('|');
				if (bar != std::string::npos)
				{
					block = lower(collapsed(inside.substr(bar + 1)));
					inside = inside.substr(0, bar);
				}
				m_sections.push_back(Section());
				section = &m_sections.back();
				section->files = pathKey(trimmed(inside));
				section->block = block;
				section->sourceLine = lineNum;
				continue;
			}
			if (section == nullptr)
			{
				errors.push_back(std::to_string(lineNum) + ": an edit before the first section");
				continue;
			}
			const size_t space = line.find(' ');
			const std::string verb = lower(line.substr(0, space));
			const std::string rest = space == std::string::npos ? std::string() : trimmed(line.substr(space + 1));
			Edit edit;
			edit.sourceLine = lineNum;
			edit.uses = 0;
			const size_t arrow = rest.find("=>");
			const std::string left = arrow == std::string::npos ? rest : trimmed(rest.substr(0, arrow));
			const std::string right = arrow == std::string::npos ? std::string() : trimmed(rest.substr(arrow + 2));
			if (verb == "replace" && arrow != std::string::npos)
			{
				edit.op = OP_REPLACE;
				edit.words = wordsOf(left);
				std::string with = right;
				const size_t when = findWord(with, "when");
				if (when != std::string::npos)
				{
					edit.when = wordsOf(with.substr(when + 4));
					with = with.substr(0, when);
					if (edit.when.empty())
					{
						errors.push_back(std::to_string(lineNum) + ": 'when' without its words");
						continue;
					}
				}
				edit.text = collapsed(with);
				if (edit.words.size() != 1)
				{
					errors.push_back(std::to_string(lineNum) + ": replace takes one word on its left");
					continue;
				}
			}
			else if (verb == "delete" && arrow == std::string::npos)
			{
				edit.op = OP_DELETE;
				edit.words = wordsOf(left);
			}
			else if (verb == "append" && arrow != std::string::npos)
			{
				edit.op = OP_APPEND;
				edit.words = wordsOf(left);
				edit.text = collapsed(right);
			}
			else if (verb == "insert" && arrow == std::string::npos)
			{
				edit.op = OP_INSERT;
				// The spaces after the one that follows "insert" stay: they indent the line within the block.
				edit.text = space == std::string::npos ? std::string() : line.substr(space + 1);
				if (section->block.empty())
				{
					errors.push_back(std::to_string(lineNum) + ": insert needs a section with a block");
					continue;
				}
			}
			else
			{
				errors.push_back(std::to_string(lineNum) + ": not an edit: '" + line + "'");
				continue;
			}
			if (edit.op != OP_INSERT && (edit.words.empty() || (edit.op != OP_DELETE && edit.text.empty())))
			{
				errors.push_back(std::to_string(lineNum) + ": an edit without its words");
				continue;
			}
			section->edits.push_back(edit);
		}
	}

	bool empty() const { return m_sections.empty(); }

	/// Whether any section edits the file of this path (any separators and case).
	bool appliesTo(const std::string& path) const
	{
		const std::string key = pathKey(path);
		for (const Section& section : m_sections)
			if (matchesPattern(section.files, key))
				return true;
		return false;
	}

	/// The text of the file of this path with its edits; changed: the lines changed, inserted or deleted.
	std::string apply(const std::string& path, const std::string& text, int& changed) const
	{
		changed = 0;
		const std::string key = pathKey(path);
		std::vector<const Section*> sections;
		for (const Section& section : m_sections)
			if (matchesPattern(section.files, key))
				sections.push_back(&section);
		if (sections.empty())
			return text;

		// The open block of each section: the indent of its first line, or -1 outside. The sections of one block each (no
		// '*' in it) are found by the first line in a map, so that hundreds of them cost a look-up a line.
		std::vector<int> open(sections.size(), -1);
		std::unordered_map<std::string, std::vector<size_t>> exact;
		std::vector<size_t> patterns;
		for (size_t i = 0; i < sections.size(); ++i)
		{
			if (sections[i]->block.empty())
				continue;
			if (sections[i]->block.find('*') == std::string::npos)
				exact[sections[i]->block].push_back(i);
			else
				patterns.push_back(i);
		}
		std::vector<char> starts(sections.size(), 0);
		std::string out;
		out.reserve(text.size() + 1024);
		size_t at = 0;
		while (at < text.size())
		{
			size_t end = text.find('\n', at);
			const bool hasNewline = end != std::string::npos;
			if (!hasNewline)
				end = text.size();
			std::string line = text.substr(at, end - at);
			at = end + 1;
			std::string eol = hasNewline ? "\n" : "";
			if (!line.empty() && line[line.size() - 1] == '\r')
			{
				line.erase(line.size() - 1);
				eol = "\r" + eol;
			}

			const std::string code = withoutComment(line);
			const int indent = indentOf(line);
			const std::string first = lower(collapsed(code));
			const bool isEnd = firstWordIs(code, "end");
			bool deleted = false;
			std::vector<std::string> inserted;

			// The sections whose blocks may start at this line.
			std::vector<size_t> starting;
			if (!first.empty())
			{
				const auto found = exact.find(first);
				if (found != exact.end())
					starting = found->second;
				for (size_t i : patterns)
					if (matchesPattern(sections[i]->block, first))
						starting.push_back(i);
			}
			for (size_t i : starting)
				starts[i] = 1;

			for (size_t i = 0; i < sections.size() && !deleted; ++i)
			{
				const Section& section = *sections[i];
				bool inside = section.block.empty();
				bool startsBlock = false;
				if (!section.block.empty())
				{
					if (open[i] < 0 && starts[i])
					{
						open[i] = indent;
						startsBlock = true;
					}
					inside = open[i] >= 0;
				}
				if (inside)
				{
					for (const Edit& edit : section.edits)
					{
						if (deleted)
							break;
						switch (edit.op)
						{
						case OP_REPLACE:
						{
							if (!edit.when.empty() && !hasWords(withoutComment(line), edit.when))
								break;
							const std::string before = line;
							line = replaceWord(line, edit.words[0], edit.text);
							if (line != before)
							{
								++edit.uses;
								++changed;
							}
							break;
						}
						case OP_DELETE:
							if (hasWords(withoutComment(line), edit.words))
							{
								deleted = true;
								++edit.uses;
								++changed;
							}
							break;
						case OP_APPEND:
						{
							const std::string lineCode = withoutComment(line);
							if (hasWords(lineCode, edit.words) && !hasWords(lineCode, wordsOf(edit.text)))
							{
								size_t cut = lineCode.size();
								while (cut > 0 && static_cast<unsigned char>(lineCode[cut - 1]) <= ' ')
									--cut;
								const std::string comment = line.substr(lineCode.size());
								line = lineCode.substr(0, cut) + " " + edit.text + (comment.empty() ? "" : " " + comment);
								++edit.uses;
								++changed;
							}
							break;
						}
						case OP_INSERT:
							if (startsBlock)
							{
								inserted.push_back(std::string(indent + 2, ' ') + edit.text);
								++edit.uses;
								++changed;
							}
							break;
						}
					}
				}
				if (open[i] >= 0 && !startsBlock && isEnd && indent <= open[i])
					open[i] = -1;
			}

			for (size_t i : starting)
				starts[i] = 0;

			if (!deleted)
				out += line + (eol.empty() && !inserted.empty() ? "\r\n" : eol);
			for (const std::string& add : inserted)
				out += add + (eol.empty() ? "\r\n" : eol);
		}
		return out;
	}

	/// The edits that changed nothing in any file so far, as "<line>: <edit>".
	std::vector<std::string> unused() const
	{
		std::vector<std::string> found;
		for (const Section& section : m_sections)
			for (const Edit& edit : section.edits)
				if (edit.uses == 0)
					found.push_back(std::to_string(edit.sourceLine) + " (section of line " + std::to_string(section.sourceLine) + ")");
		return found;
	}

	// The parts, public for the tests.

	static bool isWordChar(char c)
	{
		return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
	}

	static char lowerChar(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

	static std::string lower(const std::string& s)
	{
		std::string out = s;
		for (char& c : out)
			c = lowerChar(c);
		return out;
	}

	static std::string withoutComment(const std::string& line)
	{
		const size_t semicolon = line.find(';');
		return semicolon == std::string::npos ? line : line.substr(0, semicolon);
	}

	static std::string trimmed(const std::string& s)
	{
		size_t from = 0;
		size_t to = s.size();
		while (from < to && static_cast<unsigned char>(s[from]) <= ' ')
			++from;
		while (to > from && static_cast<unsigned char>(s[to - 1]) <= ' ')
			--to;
		return s.substr(from, to - from);
	}

	/// The text with each run of white space as one space, and none around it.
	static std::string collapsed(const std::string& s)
	{
		std::string out;
		bool space = false;
		for (char c : trimmed(s))
		{
			if (static_cast<unsigned char>(c) <= ' ')
				space = true;
			else
			{
				if (space && !out.empty())
					out += ' ';
				space = false;
				out += c;
			}
		}
		return out;
	}

	/// The words of a text: its runs of letters, digits and '_'.
	static std::vector<std::string> wordsOf(const std::string& s)
	{
		std::vector<std::string> words;
		std::string word;
		for (char c : s)
		{
			if (isWordChar(c))
				word += c;
			else if (!word.empty())
			{
				words.push_back(word);
				word.clear();
			}
		}
		if (!word.empty())
			words.push_back(word);
		return words;
	}

	/// Where a whole word is in a text from a place on, compared without case, or npos.
	static size_t findWord(const std::string& text, const std::string& word, size_t from = 0)
	{
		if (word.empty())
			return std::string::npos;
		const std::string lowText = lower(text);
		const std::string lowWord = lower(word);
		for (size_t at = lowText.find(lowWord, from); at != std::string::npos; at = lowText.find(lowWord, at + 1))
		{
			const bool startsWord = at == 0 || !isWordChar(text[at - 1]);
			const bool endsWord = at + word.size() >= text.size() || !isWordChar(text[at + word.size()]);
			if (startsWord && endsWord)
				return at;
		}
		return std::string::npos;
	}

	static bool hasWords(const std::string& text, const std::vector<std::string>& words)
	{
		for (const std::string& word : words)
			if (findWord(text, word) == std::string::npos)
				return false;
		return !words.empty();
	}

	/// The line with each whole word replaced, outside its comment.
	static std::string replaceWord(const std::string& line, const std::string& word, const std::string& with)
	{
		const std::string code = withoutComment(line);
		std::string out;
		size_t at = 0;
		for (size_t found = findWord(code, word); found != std::string::npos; found = findWord(code, word, at))
		{
			out += code.substr(at, found - at) + with;
			at = found + word.size();
		}
		out += code.substr(at);
		return out + line.substr(code.size());
	}

	static bool firstWordIs(const std::string& code, const char* word)
	{
		const std::vector<std::string> words = wordsOf(code);
		return !words.empty() && lower(words[0]) == word;
	}

	static int indentOf(const std::string& line)
	{
		int indent = 0;
		while (indent < static_cast<int>(line.size()) && static_cast<unsigned char>(line[indent]) <= ' ')
			++indent;
		return indent;
	}

	static std::string pathKey(const std::string& path)
	{
		std::string key;
		for (char c : path)
			key += (c == '/') ? '\\' : lowerChar(c);
		while (key.size() >= 2 && key[0] == '.' && key[1] == '\\')
			key.erase(0, 2);
		return key;
	}

	/// Whether a text matches a pattern where '*' is any text (both already lower case).
	static bool matchesPattern(const std::string& pattern, const std::string& text)
	{
		size_t p = 0, t = 0, star = std::string::npos, mark = 0;
		while (t < text.size())
		{
			if (p < pattern.size() && pattern[p] == '*')
			{
				star = p++;
				mark = t;
			}
			else if (p < pattern.size() && pattern[p] == text[t])
			{
				++p;
				++t;
			}
			else if (star != std::string::npos)
			{
				p = star + 1;
				t = ++mark;
			}
			else
				return false;
		}
		while (p < pattern.size() && pattern[p] == '*')
			++p;
		return p == pattern.size();
	}

private:
	std::vector<Section> m_sections;
};
