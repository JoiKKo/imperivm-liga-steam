// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (C) 2026 THIONG
// Part of Imperivm Resurrected. GPL-3.0-or-later license with an exception for Steamworks: see LICENSE and ADDITIONAL-PERMISSION.md.
#include "ui/textedit.h"
#include "check.h"

int main()
{
	using namespace ui;
	const wchar_t lines[] = L"¡Hola!\r\nniño\t🏹\nRoma\u2028y\u2029Cartago\x01";
	CHECK_EQ(ClipboardLine(lines, _countof(lines), true), "¡Hola! niño 🏹 Roma y Cartago");
	CHECK_EQ(ClipboardLine(L"ab\r\nc\td", 7, false), "abcd");
	CHECK_EQ(ClipboardLine(L"abc", 2, true), "ab");
	CHECK_EQ(ClipboardLine(L"ab\0xyz", 6, true), "ab");
	CHECK_EQ(ClipboardLine(L"\x03\x16", 2, true), "");

	std::string text = "¡Vamos a Roma!";
	EditState edit;
	EditToEnd(text, edit);
	CHECK_EQ(EditCopyText(text, edit, true), text);
	CHECK(EditCopyText(text, edit, false).empty());
	edit.anchor--;
	edit.caret = edit.anchor - 4;
	CHECK_EQ(EditCopyText(text, edit, true), "Roma");
	CHECK(!EditInsert(text, edit, "", 200));
	CHECK_EQ(EditSelected(text, edit), "Roma");
	CHECK(EditInsert(text, edit, "León", 200));
	CHECK_EQ(text, "¡Vamos a León!");
	CHECK(!HasSel(edit));
	CHECK_EQ(edit.caret, static_cast<int>(text.size()) - 1);
	EditSelectAll(text, edit);
	CHECK(EditInsert(text, edit, "á", 2));
	CHECK_EQ(text, "á");
	CHECK(!EditChar(text, edit, 22, 200));
	for (const int limit : {200, 250}) {
		text.assign(limit - 2, 'x');
		EditToEnd(text, edit);
		CHECK(EditInsert(text, edit, "ñ🏹", limit));
		CHECK_EQ(text, std::string(limit - 2, 'x') + "ñ");
		edit.anchor -= 2;
		CHECK(!EditInsert(text, edit, "🏹", limit));
		CHECK_EQ(EditSelected(text, edit), "ñ");
		CHECK(EditInsert(text, edit, "!", limit));
		CHECK_EQ(text, std::string(limit - 2, 'x') + "!");
	}
	return test::Summary("chatclipboard");
}
