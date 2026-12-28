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

// Made by tools/commanders-text/make_texts.py from its texts.json: edit those, not this.
// The languages as the game names them (GetRegistryLanguage), and the texts by CommandersTextId in those languages.

static const char* const COMMANDERS_TEXT_LANGUAGES[] = { "english", "german", "french", "spanish", "italian", "polish", "russian", "brazilian", "arabic", "chinese", "korean" };

static const WideChar* const COMMANDERS_TEXTS[CT_COUNT][11] =
{
	// CT_WATCH_REFUSED: This game cannot be watched any more.
	{
		L"This game cannot be watched any more.", // english
		L"Dieses Spiel kann nicht mehr angesehen werden.", // german
		L"Cette partie ne peut plus \u00EAtre regard\u00E9e.", // french
		L"Esta partida ya no se puede ver.", // spanish
		L"Questa partita non pu\u00F2 pi\u00F9 essere guardata.", // italian
		L"Tej gry nie mo\u017Cna ju\u017C ogl\u0105da\u0107.", // polish
		L"\u042D\u0442\u0443 \u0438\u0433\u0440\u0443 \u0431\u043E\u043B\u044C\u0448\u0435 \u043D\u0435\u043B\u044C\u0437\u044F \u0441\u043C\u043E\u0442\u0440\u0435\u0442\u044C.", // russian
		L"Esta partida n\u00E3o pode mais ser assistida.", // brazilian
		L".\uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627 \u0647\uFEAC\uFEEB \u0629\uFEAA\uFEEB\uFE8E\uFEB8\uFEE3 \u0646\uFE8E\uFEDC\uFEE3\uFEF9\uFE8E\uFE91 \uFEAA\uFECC\uFEF3 \uFEE2\uFEDF", // arabic
		L"\u6B64\u904A\u6232\u5DF2\u7121\u6CD5\u518D\u89C0\u770B\u3002", // chinese
		L"\uC774 \uAC8C\uC784\uC740 \uB354 \uC774\uC0C1 \uAD00\uC804\uD560 \uC218 \uC5C6\uC2B5\uB2C8\uB2E4.", // korean
	},
	// CT_BROADCAST_STARTS: The broadcast starts in %u seconds.
	{
		L"The broadcast starts in %u seconds.", // english
		L"Die \u00DCbertragung beginnt in %u Sekunden.", // german
		L"La diffusion commence dans %u secondes.", // french
		L"La transmisi\u00F3n empieza en %u segundos.", // spanish
		L"La trasmissione inizia tra %u secondi.", // italian
		L"Transmisja zacznie si\u0119 za %u s.", // polish
		L"\u0422\u0440\u0430\u043D\u0441\u043B\u044F\u0446\u0438\u044F \u043D\u0430\u0447\u043D\u0451\u0442\u0441\u044F \u0447\u0435\u0440\u0435\u0437 %u \u0441.", // russian
		L"A transmiss\u00E3o come\u00E7a em %u segundos.", // brazilian
		L".\u062B %u \uFEAA\uFECC\uFE91 \uFE9A\uFE92\uFEDF\u0627 \u0623\uFEAA\uFE92\uFEF3", // arabic
		L"\u8F49\u64AD\u5C07\u5728 %u \u79D2\u5F8C\u958B\u59CB\u3002", // chinese
		L"\uC911\uACC4\uAC00 %u\uCD08 \uD6C4\uC5D0 \uC2DC\uC791\uB429\uB2C8\uB2E4.", // korean
	},
	// CT_RECONNECTED: Connected to the server again.
	{
		L"Connected to the server again.", // english
		L"Wieder mit dem Server verbunden.", // german
		L"Reconnect\u00E9 au serveur.", // french
		L"Conectado de nuevo al servidor.", // spanish
		L"Di nuovo connesso al server.", // italian
		L"Ponownie po\u0142\u0105czono z serwerem.", // polish
		L"\u0421\u043D\u043E\u0432\u0430 \u043F\u043E\u0434\u043A\u043B\u044E\u0447\u0435\u043D\u043E \u043A \u0441\u0435\u0440\u0432\u0435\u0440\u0443.", // russian
		L"Conectado ao servidor novamente.", // brazilian
		L".\u0627\u062F\uFEAA\uFEA0\uFEE3 \u0645\u062F\uFE8E\uFEA8\uFEDF\uFE8E\uFE91 \u0644\uFE8E\uFEBC\uFE97\uFEFB\u0627 \uFEE2\uFE97", // arabic
		L"\u5DF2\u91CD\u65B0\u9023\u7DDA\u5230\u4F3A\u670D\u5668\u3002", // chinese
		L"\uC11C\uBC84\uC5D0 \uB2E4\uC2DC \uC811\uC18D\uD588\uC2B5\uB2C8\uB2E4.", // korean
	},
	// CT_RECONNECTING: Connecting to the server again.
	{
		L"Connecting to the server again.", // english
		L"Verbindung zum Server wird wiederhergestellt.", // german
		L"Reconnexion au serveur en cours.", // french
		L"Volviendo a conectar con el servidor.", // spanish
		L"Riconnessione al server in corso.", // italian
		L"Ponowne \u0142\u0105czenie z serwerem.", // polish
		L"\u041F\u043E\u0432\u0442\u043E\u0440\u043D\u043E\u0435 \u043F\u043E\u0434\u043A\u043B\u044E\u0447\u0435\u043D\u0438\u0435 \u043A \u0441\u0435\u0440\u0432\u0435\u0440\u0443.", // russian
		L"Reconectando ao servidor.", // brazilian
		L".\u0645\u062F\uFE8E\uFEA8\uFEDF\uFE8E\uFE91 \u0644\uFE8E\uFEBC\uFE97\uFEFB\u0627 \u0629\u062F\uFE8E\uFECB\u0625 \u0631\uFE8E\uFE9F", // arabic
		L"\u6B63\u5728\u91CD\u65B0\u9023\u7DDA\u5230\u4F3A\u670D\u5668\u3002", // chinese
		L"\uC11C\uBC84\uC5D0 \uB2E4\uC2DC \uC811\uC18D\uD558\uB294 \uC911\uC785\uB2C8\uB2E4.", // korean
	},
	// CT_SERVER_GONE: The server stopped answering. The game is over.
	{
		L"The server stopped answering. The game is over.", // english
		L"Der Server antwortet nicht mehr. Das Spiel ist vorbei.", // german
		L"Le serveur ne r\u00E9pond plus. La partie est termin\u00E9e.", // french
		L"El servidor dej\u00F3 de responder. La partida ha terminado.", // spanish
		L"Il server ha smesso di rispondere. La partita \u00E8 finita.", // italian
		L"Serwer przesta\u0142 odpowiada\u0107. Gra si\u0119 sko\u0144czy\u0142a.", // polish
		L"\u0421\u0435\u0440\u0432\u0435\u0440 \u043F\u0435\u0440\u0435\u0441\u0442\u0430\u043B \u043E\u0442\u0432\u0435\u0447\u0430\u0442\u044C. \u0418\u0433\u0440\u0430 \u043E\u043A\u043E\u043D\u0447\u0435\u043D\u0430.", // russian
		L"O servidor parou de responder. A partida acabou.", // brazilian
		L".\uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627 \uFE96\uFEEC\uFE98\uFEE7\u0627 .\uFE94\uFE91\uFE8E\uFEA0\uFE98\uFEB3\uFEFB\u0627 \uFEE6\uFECB \u0645\u062F\uFE8E\uFEA8\uFEDF\u0627 \uFED2\uFED7\uFEEE\uFE97", // arabic
		L"\u4F3A\u670D\u5668\u5DF2\u505C\u6B62\u56DE\u61C9\u3002\u904A\u6232\u7D50\u675F\u3002", // chinese
		L"\uC11C\uBC84\uAC00 \uB354 \uC774\uC0C1 \uC751\uB2F5\uD558\uC9C0 \uC54A\uC2B5\uB2C8\uB2E4. \uAC8C\uC784\uC774 \uC885\uB8CC\uB418\uC5C8\uC2B5\uB2C8\uB2E4.", // korean
	},
	// CT_SERVER_SILENT: No answer from the server. The game ends if it does not answer soon.
	{
		L"No answer from the server. The game ends if it does not answer soon.", // english
		L"Keine Antwort vom Server. Das Spiel endet, wenn er nicht bald antwortet.", // german
		L"Le serveur ne r\u00E9pond pas. La partie prendra fin s'il ne r\u00E9pond pas bient\u00F4t.", // french
		L"El servidor no responde. La partida terminar\u00E1 si no responde pronto.", // spanish
		L"Nessuna risposta dal server. La partita finir\u00E0 se non risponde presto.", // italian
		L"Brak odpowiedzi serwera. Gra si\u0119 zako\u0144czy, je\u015Bli wkr\u00F3tce nie odpowie.", // polish
		L"\u0421\u0435\u0440\u0432\u0435\u0440 \u043D\u0435 \u043E\u0442\u0432\u0435\u0447\u0430\u0435\u0442. \u0415\u0441\u043B\u0438 \u043E\u043D \u0441\u043A\u043E\u0440\u043E \u043D\u0435 \u043E\u0442\u0432\u0435\u0442\u0438\u0442, \u0438\u0433\u0440\u0430 \u0437\u0430\u043A\u043E\u043D\u0447\u0438\u0442\u0441\u044F.", // russian
		L"Sem resposta do servidor. A partida termina se ele n\u00E3o responder logo.", // brazilian
		L".\uFE8E\uFE92\uFEF3\uFEAE\uFED7 \uFE90\uFEA0\uFE98\uFEB4\uFEF3 \uFEE2\uFEDF \u0646\u0625 \uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627 \uFEF2\uFEEC\uFE98\uFEE8\uFE98\uFEB3 .\u0645\u062F\uFE8E\uFEA8\uFEDF\u0627 \uFEE6\uFEE3 \uFE94\uFE91\uFE8E\uFEA0\uFE98\uFEB3\u0627 \uFEFB", // arabic
		L"\u4F3A\u670D\u5668\u6C92\u6709\u56DE\u61C9\u3002\u82E5\u4E0D\u76E1\u5FEB\u56DE\u61C9\uFF0C\u904A\u6232\u5C07\u6703\u7D50\u675F\u3002", // chinese
		L"\uC11C\uBC84\uAC00 \uC751\uB2F5\uD558\uC9C0 \uC54A\uC2B5\uB2C8\uB2E4. \uACE7 \uC751\uB2F5\uD558\uC9C0 \uC54A\uC73C\uBA74 \uAC8C\uC784\uC774 \uC885\uB8CC\uB429\uB2C8\uB2E4.", // korean
	},
	// CT_SERVER_BACK: The server answers again.
	{
		L"The server answers again.", // english
		L"Der Server antwortet wieder.", // german
		L"Le serveur r\u00E9pond de nouveau.", // french
		L"El servidor vuelve a responder.", // spanish
		L"Il server risponde di nuovo.", // italian
		L"Serwer zn\u00F3w odpowiada.", // polish
		L"\u0421\u0435\u0440\u0432\u0435\u0440 \u0441\u043D\u043E\u0432\u0430 \u043E\u0442\u0432\u0435\u0447\u0430\u0435\u0442.", // russian
		L"O servidor voltou a responder.", // brazilian
		L".\uFE94\uFE91\uFE8E\uFEA0\uFE98\uFEB3\uFEFB\u0627 \uFEF0\uFEDF\u0625 \u0645\u062F\uFE8E\uFEA8\uFEDF\u0627 \u062F\uFE8E\uFECB", // arabic
		L"\u4F3A\u670D\u5668\u91CD\u65B0\u56DE\u61C9\u3002", // chinese
		L"\uC11C\uBC84\uAC00 \uB2E4\uC2DC \uC751\uB2F5\uD569\uB2C8\uB2E4.", // korean
	},
	// CT_GAME_GOES_ON: The game goes on.
	{
		L"The game goes on.", // english
		L"Das Spiel geht weiter.", // german
		L"La partie reprend.", // french
		L"La partida contin\u00FAa.", // spanish
		L"La partita riprende.", // italian
		L"Gra toczy si\u0119 dalej.", // polish
		L"\u0418\u0433\u0440\u0430 \u043F\u0440\u043E\u0434\u043E\u043B\u0436\u0430\u0435\u0442\u0441\u044F.", // russian
		L"A partida continua.", // brazilian
		L".\uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627 \uFEAE\uFEE4\uFE98\uFEB4\uFE97", // arabic
		L"\u904A\u6232\u7E7C\u7E8C\u3002", // chinese
		L"\uAC8C\uC784\uC774 \uACC4\uC18D\uB429\uB2C8\uB2E4.", // korean
	},
	// CT_PAUSED: The game is paused, %u s left.
	{
		L"The game is paused, %u s left.", // english
		L"Das Spiel ist pausiert, noch %u s.", // german
		L"La partie est en pause, encore %u s.", // french
		L"La partida est\u00E1 en pausa, quedan %u s.", // spanish
		L"La partita \u00E8 in pausa, mancano %u s.", // italian
		L"Gra jest wstrzymana, zosta\u0142o %u s.", // polish
		L"\u0418\u0433\u0440\u0430 \u043D\u0430 \u043F\u0430\u0443\u0437\u0435, \u043E\u0441\u0442\u0430\u043B\u043E\u0441\u044C %u \u0441.", // russian
		L"A partida est\u00E1 pausada, restam %u s.", // brazilian
		L".\u062B %u \uFEF2\uFED8\uFE91 \u060C\uFE8E\uFE98\uFED7\uFE86\uFEE3 \uFE94\uFED4\uFED7\uFEEE\uFE98\uFEE3 \uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627", // arabic
		L"\u904A\u6232\u5DF2\u66AB\u505C\uFF0C\u5269\u9918 %u \u79D2\u3002", // chinese
		L"\uAC8C\uC784\uC774 \uC77C\uC2DC\uC815\uC9C0\uB418\uC5C8\uC2B5\uB2C8\uB2E4. %u\uCD08 \uB0A8\uC558\uC2B5\uB2C8\uB2E4.", // korean
	},
	// CT_PAUSED_SOLO: The game is paused until it goes on.
	{
		L"The game is paused until it goes on.", // english
		L"Das Spiel ist pausiert, bis es weitergeht.", // german
		L"La partie est en pause tant qu'elle ne reprend pas.", // french
		L"La partida est\u00E1 en pausa hasta que contin\u00FAe.", // spanish
		L"La partita \u00E8 in pausa fino a quando non riprende.", // italian
		L"Gra jest wstrzymana, dop\u00F3ki nie zostanie wznowiona.", // polish
		L"\u0418\u0433\u0440\u0430 \u043D\u0430 \u043F\u0430\u0443\u0437\u0435, \u043F\u043E\u043A\u0430 \u0435\u0451 \u043D\u0435 \u043F\u0440\u043E\u0434\u043E\u043B\u0436\u0430\u0442.", // russian
		L"A partida est\u00E1 pausada at\u00E9 continuar.", // brazilian
		L".\uFEAE\uFEE4\uFE98\uFEB4\uFE97 \uFEF0\uFE98\uFEA3 \uFE8E\uFE98\uFED7\uFE86\uFEE3 \uFE94\uFED4\uFED7\uFEEE\uFE98\uFEE3 \uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627", // arabic
		L"\u904A\u6232\u5DF2\u66AB\u505C\uFF0C\u7B49\u5F85\u7E7C\u7E8C\u3002", // chinese
		L"\uAC8C\uC784 \uC77C\uC2DC\uC815\uC9C0: \uAC8C\uC784\uC774 \uACC4\uC18D\uB418\uAE30\uB97C \uAE30\uB2E4\uB9AC\uB294 \uC911.", // korean
	},
	// CT_PAUSED_WAITING: Game paused: waiting for %ls to reconnect, %u s left. Orders wait until the game goes on.
	{
		L"Game paused: waiting for %ls to reconnect, %u s left. Orders wait until the game goes on.", // english
		L"Spiel pausiert: Warten auf die erneute Verbindung von %ls, noch %u s. Befehle warten, bis das Spiel weitergeht.", // german
		L"Partie en pause\u00A0: en attente de la reconnexion de %ls, encore %u s. Les ordres attendent la reprise de la partie.", // french
		L"Partida en pausa: esperando a que %ls se reconecte, quedan %u s. Las \u00F3rdenes esperan hasta que la partida contin\u00FAe.", // spanish
		L"Partita in pausa: in attesa che %ls si riconnetta, mancano %u s. Gli ordini attendono la ripresa della partita.", // italian
		L"Gra wstrzymana: czekamy, a\u017C %ls po\u0142\u0105czy si\u0119 ponownie, zosta\u0142o %u s. Rozkazy czekaj\u0105, a\u017C gra ruszy dalej.", // polish
		L"\u0418\u0433\u0440\u0430 \u043D\u0430 \u043F\u0430\u0443\u0437\u0435: \u0436\u0434\u0451\u043C \u043F\u0435\u0440\u0435\u043F\u043E\u0434\u043A\u043B\u044E\u0447\u0435\u043D\u0438\u044F %ls, \u043E\u0441\u0442\u0430\u043B\u043E\u0441\u044C %u \u0441. \u041F\u0440\u0438\u043A\u0430\u0437\u044B \u0432\u044B\u043F\u043E\u043B\u043D\u044F\u0442\u0441\u044F, \u043A\u043E\u0433\u0434\u0430 \u0438\u0433\u0440\u0430 \u043F\u0440\u043E\u0434\u043E\u043B\u0436\u0438\u0442\u0441\u044F.", // russian
		L"Partida pausada: aguardando %ls reconectar, restam %u s. As ordens aguardam at\u00E9 a partida continuar.", // brazilian
		L".\uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627 \uFEAE\uFEE4\uFE98\uFEB4\uFE97 \uFEF0\uFE98\uFEA3 \uFEAE\uFEE3\u0627\u0648\uFEF7\u0627 \uFEAE\uFEC8\uFE98\uFEE8\uFE97 .%ls | %u s :\u0629\u062F\uFEEE\uFECB \u0631\uFE8E\uFEC8\uFE98\uFEE7\uFE8E\uFE91 \uFE8E\uFE98\uFED7\uFE86\uFEE3 \uFE94\uFED4\uFED7\uFEEE\uFE98\uFEE3 \uFE94\uFE92\uFECC\uFEE0\uFEDF\u0627", // arabic
		L"\u904A\u6232\u5DF2\u66AB\u505C\uFF1A\u7B49\u5F85 %ls \u91CD\u65B0\u9023\u7DDA\uFF0C\u5269\u9918 %u \u79D2\u3002\u6307\u4EE4\u5C07\u5728\u904A\u6232\u7E7C\u7E8C\u5F8C\u57F7\u884C\u3002", // chinese
		L"\uAC8C\uC784 \uC77C\uC2DC\uC815\uC9C0: %ls \uB2D8\uC758 \uC7AC\uC811\uC18D\uC744 \uAE30\uB2E4\uB9AC\uB294 \uC911, %u\uCD08 \uB0A8\uC74C. \uBA85\uB839\uC740 \uAC8C\uC784\uC774 \uACC4\uC18D\uB418\uBA74 \uC2E4\uD589\uB429\uB2C8\uB2E4.", // korean
	},
	// CT_PAUSE_ASKED: %ls asks for a pause. Esc to agree.
	{
		L"%ls asks for a pause. Esc to agree.", // english
		L"%ls bittet um eine Pause. Esc zum Zustimmen.", // german
		L"%ls demande une pause. \u00C9chap pour accepter.", // french
		L"%ls pide una pausa. Esc para aceptar.", // spanish
		L"%ls chiede una pausa. Esc per accettare.", // italian
		L"%ls prosi o pauz\u0119. Esc, aby si\u0119 zgodzi\u0107.", // polish
		L"%ls \u043F\u0440\u043E\u0441\u0438\u0442 \u043F\u0430\u0443\u0437\u0443. Esc \u2014 \u0447\u0442\u043E\u0431\u044B \u0441\u043E\u0433\u043B\u0430\u0441\u0438\u0442\u044C\u0441\u044F.", // russian
		L"%ls pede uma pausa. Esc para concordar.", // brazilian
		L".\uFE94\uFED8\uFED3\u0627\uFEEE\uFEE4\uFEE0\uFEDF Esc \uFEC2\uFED0\uFEBF\u0627 .\uFE8E\uFE98\uFED7\uFE86\uFEE3 \uFE8E\uFED3\uFE8E\uFED8\uFEF3\u0625 \uFE90\uFEE0\uFEC4\uFEF3 %ls", // arabic
		L"%ls \u8981\u6C42\u66AB\u505C\u3002\u6309 Esc \u540C\u610F\u3002", // chinese
		L"\uC77C\uC2DC\uC815\uC9C0 \uC694\uCCAD: %ls. Esc\uB97C \uB20C\uB7EC \uB3D9\uC758\uD558\uC138\uC694.", // korean
	},
	// CT_SOMEONE: A player
	{
		L"A player", // english
		L"Ein Spieler", // german
		L"Un joueur", // french
		L"Un jugador", // spanish
		L"Un giocatore", // italian
		L"Gracz", // polish
		L"\u0418\u0433\u0440\u043E\u043A", // russian
		L"Um jogador", // brazilian
		L"\uFE90\uFECB\uFEFB", // arabic
		L"\u67D0\u4F4D\u73A9\u5BB6", // chinese
		L"\uD55C \uD50C\uB808\uC774\uC5B4", // korean
	},
	// CT_PAUSE_MINE: You asked for a pause | %d/%d | %d s
	{
		L"You asked for a pause | %d/%d | %d s", // english
		L"Du hast um eine Pause gebeten | %d/%d | %d s", // german
		L"Vous avez demand\u00E9 une pause | %d/%d | %d\u00A0s", // french
		L"Pides una pausa | %d/%d | %d s", // spanish
		L"Hai chiesto una pausa | %d/%d | %d s", // italian
		L"Prosisz o pauz\u0119 | %d/%d | %d s", // polish
		L"\u0412\u044B \u043F\u043E\u043F\u0440\u043E\u0441\u0438\u043B\u0438 \u043F\u0430\u0443\u0437\u0443 | %d/%d | %d \u0441", // russian
		L"Voc\u00EA pediu uma pausa | %d/%d | %d s", // brazilian
		L"%d/%d | %d s | \uFE8E\uFE98\uFED7\uFE86\uFEE3 \uFE8E\uFED3\uFE8E\uFED8\uFEF3\u0625 \uFE96\uFE92\uFEE0\uFEC3", // arabic
		L"\u4F60\u5DF2\u8ACB\u6C42\u66AB\u505C | %d/%d | %d \u79D2", // chinese
		L"\uC77C\uC2DC\uC815\uC9C0\uB97C \uC694\uCCAD\uD588\uC2B5\uB2C8\uB2E4 | %d/%d | %d\uCD08", // korean
	},
	// CT_PAUSE_THEIRS: %ls asks for a pause | %d/%d | %d s
	{
		L"%ls asks for a pause | %d/%d | %d s", // english
		L"%ls bittet um eine Pause | %d/%d | %d s", // german
		L"%ls demande une pause | %d/%d | %d\u00A0s", // french
		L"%ls pide una pausa | %d/%d | %d s", // spanish
		L"%ls chiede una pausa | %d/%d | %d s", // italian
		L"%ls prosi o pauz\u0119 | %d/%d | %d s", // polish
		L"%ls \u043F\u0440\u043E\u0441\u0438\u0442 \u043F\u0430\u0443\u0437\u0443 | %d/%d | %d \u0441", // russian
		L"%ls pede uma pausa | %d/%d | %d s", // brazilian
		L"%ls | %d/%d | %d s :\uFE8E\uFE98\uFED7\uFE86\uFEE3 \uFE8E\uFED3\uFE8E\uFED8\uFEF3\u0625 \uFE90\uFEE0\uFEC4\uFEF3", // arabic
		L"%ls \u8ACB\u6C42\u66AB\u505C | %d/%d | %d \u79D2", // chinese
		L"%ls\uB2D8\uC774 \uC77C\uC2DC\uC815\uC9C0\uB97C \uC694\uCCAD\uD588\uC2B5\uB2C8\uB2E4 | %d/%d | %d\uCD08", // korean
	},
	// CT_PAUSE_AGREE: AGREE
	{
		L"AGREE", // english
		L"ZUSTIMMEN", // german
		L"ACCEPTER", // french
		L"ACEPTAR", // spanish
		L"ACCETTA", // italian
		L"ZGODA", // polish
		L"\u0421\u041E\u0413\u041B\u0410\u0421\u0415\u041D", // russian
		L"CONCORDAR", // brazilian
		L"\uFED6\uFED3\u0627\u0648\u0623", // arabic
		L"\u540C\u610F", // chinese
		L"\uB3D9\uC758", // korean
	},
	// CT_BENCH_LOADING: BENCHMARK | LOADING...
	{
		L"BENCHMARK | LOADING...", // english
		L"BENCHMARK | L\u00C4DT...", // german
		L"BENCHMARK | CHARGEMENT...", // french
		L"BENCHMARK | CARGANDO...", // spanish
		L"BENCHMARK | CARICAMENTO...", // italian
		L"BENCHMARK | WCZYTYWANIE...", // polish
		L"\u0411\u0415\u041D\u0427\u041C\u0410\u0420\u041A | \u0417\u0410\u0413\u0420\u0423\u0417\u041A\u0410...", // russian
		L"BENCHMARK | CARREGANDO...", // brazilian
		L"...\uFEDE\uFEF4\uFEE4\uFEA4\uFE98\uFEDF\u0627 \u0631\uFE8E\uFE9F | \u0621\u0627\u062F\uFEF7\u0627 \u0631\uFE8E\uFE92\uFE98\uFEA7\u0627", // arabic
		L"\u57FA\u6E96\u6E2C\u8A66 | \u8F09\u5165\u4E2D...", // chinese
		L"\uBCA4\uCE58\uB9C8\uD06C | \uBD88\uB7EC\uC624\uB294 \uC911...", // korean
	},
	// CT_BENCH_LEFT: BENCHMARK | %ls LEFT | %d FPS
	{
		L"BENCHMARK | %ls LEFT | %d FPS", // english
		L"BENCHMARK | NOCH %ls | %d FPS", // german
		L"BENCHMARK | RESTE %ls | %d IPS", // french
		L"BENCHMARK | QUEDAN %ls | %d FPS", // spanish
		L"BENCHMARK | MANCANO %ls | %d FPS", // italian
		L"BENCHMARK | ZOSTA\u0141O %ls | %d FPS", // polish
		L"\u0411\u0415\u041D\u0427\u041C\u0410\u0420\u041A | \u041E\u0421\u0422\u0410\u041B\u041E\u0421\u042C %ls | %d FPS", // russian
		L"BENCHMARK | FALTAM %ls | %d FPS", // brazilian
		L"%ls | %d FPS \uFEF2\uFED8\uFE91 | \u0621\u0627\u062F\uFEF7\u0627 \u0631\uFE8E\uFE92\uFE98\uFEA7\u0627", // arabic
		L"\u57FA\u6E96\u6E2C\u8A66 | \u5269\u9918 %ls | %d FPS", // chinese
		L"\uBCA4\uCE58\uB9C8\uD06C | %ls \uB0A8\uC74C | %d FPS", // korean
	},
	// CT_BENCH_FINISHING: BENCHMARK | FINISHING...
	{
		L"BENCHMARK | FINISHING...", // english
		L"BENCHMARK | ENDET...", // german
		L"BENCHMARK | FINALISATION...", // french
		L"BENCHMARK | TERMINANDO...", // spanish
		L"BENCHMARK | IN CHIUSURA...", // italian
		L"BENCHMARK | KO\u0143CZENIE...", // polish
		L"\u0411\u0415\u041D\u0427\u041C\u0410\u0420\u041A | \u0417\u0410\u0412\u0415\u0420\u0428\u0415\u041D\u0418\u0415...", // russian
		L"BENCHMARK | FINALIZANDO...", // brazilian
		L"...\u0621\uFE8E\uFEEC\uFEE7\uFEF9\u0627 \u0631\uFE8E\uFE9F | \u0621\u0627\u062F\uFEF7\u0627 \u0631\uFE8E\uFE92\uFE98\uFEA7\u0627", // arabic
		L"\u57FA\u6E96\u6E2C\u8A66 | \u5373\u5C07\u5B8C\u6210...", // chinese
		L"\uBCA4\uCE58\uB9C8\uD06C | \uB9C8\uBB34\uB9AC \uC911...", // korean
	},
	// CT_BENCH_STOPPING: STOPPING THE BENCHMARK...
	{
		L"STOPPING THE BENCHMARK...", // english
		L"BENCHMARK WIRD GESTOPPT...", // german
		L"FIN DU BENCHMARK...", // french
		L"DETENIENDO EL BENCHMARK...", // spanish
		L"ARRESTO DEL BENCHMARK...", // italian
		L"ZATRZYMYWANIE BENCHMARKU...", // polish
		L"\u041E\u0421\u0422\u0410\u041D\u0410\u0412\u041B\u0418\u0412\u0410\u0415\u041C \u0411\u0415\u041D\u0427\u041C\u0410\u0420\u041A...", // russian
		L"PARANDO O BENCHMARK...", // brazilian
		L"...\u0621\u0627\u062F\uFEF7\u0627 \u0631\uFE8E\uFE92\uFE98\uFEA7\u0627 \u0641\uFE8E\uFED8\uFEF3\u0625 \u0631\uFE8E\uFE9F", // arabic
		L"\u6B63\u5728\u505C\u6B62\u57FA\u6E96\u6E2C\u8A66...", // chinese
		L"\uBCA4\uCE58\uB9C8\uD06C \uC911\uC9C0 \uC911...", // korean
	},
	// CT_BENCH_STOP: STOP
	{
		L"STOP", // english
		L"STOPP", // german
		L"STOP", // french
		L"DETENER", // spanish
		L"FERMA", // italian
		L"ZATRZYMAJ", // polish
		L"\u0421\u0422\u041E\u041F", // russian
		L"PARAR", // brazilian
		L"\u0641\uFE8E\uFED8\uFEF3\u0625", // arabic
		L"\u505C\u6B62", // chinese
		L"\uC911\uC9C0", // korean
	},
	// CT_CHAT_SPECTATORS: [spectators]
	{
		L"[spectators] ", // english
		L"[Zuschauer] ", // german
		L"[spectateurs] ", // french
		L"[espectadores] ", // spanish
		L"[spettatori] ", // italian
		L"[widzowie] ", // polish
		L"[\u0437\u0440\u0438\u0442\u0435\u043B\u044F\u043C] ", // russian
		L"[espectadores] ", // brazilian
		L"[\uFEE6\uFEF3\uFEAA\uFEEB\uFE8E\uFEB8\uFEE4\uFEDF\u0627] ", // arabic
		L"[\u89C0\u6230\u8005] ", // chinese
		L"[\uAD00\uC804\uC790] ", // korean
	},
	// CT_CHAT_ALLIES: [to allies]
	{
		L"[to allies] ", // english
		L"[Verb\u00FCndete] ", // german
		L"[alli\u00E9s] ", // french
		L"[aliados] ", // spanish
		L"[alleati] ", // italian
		L"[sojusznicy] ", // polish
		L"[\u0441\u043E\u044E\u0437\u043D\u0438\u043A\u0430\u043C] ", // russian
		L"[aliados] ", // brazilian
		L"[\u0621\uFE8E\uFED4\uFEE0\uFEA4\uFEDF\u0627] ", // arabic
		L"[\u76DF\u53CB] ", // chinese
		L"[\uB3D9\uB9F9] ", // korean
	},
	// CT_CHAT_TO_EVERYONE: Everyone:
	{
		L"Everyone:", // english
		L"Alle:", // german
		L"Tous:", // french
		L"Todos:", // spanish
		L"Tutti:", // italian
		L"Wszyscy:", // polish
		L"\u0412\u0441\u0435\u043C:", // russian
		L"Todos:", // brazilian
		L":\uFECA\uFEF4\uFEE4\uFEA0\uFEDF\u0627", // arabic
		L"\u6240\u6709\u4EBA:", // chinese
		L"\uBAA8\uB450:", // korean
	},
	// CT_CHAT_TO_ALLIES: Allies:
	{
		L"Allies:", // english
		L"Verb\u00FCndete:", // german
		L"Alli\u00E9s:", // french
		L"Aliados:", // spanish
		L"Alleati:", // italian
		L"Sojusznicy:", // polish
		L"\u0421\u043E\u044E\u0437\u043D\u0438\u043A\u0430\u043C:", // russian
		L"Aliados:", // brazilian
		L":\u0621\uFE8E\uFED4\uFEE0\uFEA4\uFEDF\u0627", // arabic
		L"\u76DF\u53CB:", // chinese
		L"\uB3D9\uB9F9:", // korean
	},
	// CT_CHAT_TO_SPECTATORS: Spectators:
	{
		L"Spectators:", // english
		L"Zuschauer:", // german
		L"Spectateurs:", // french
		L"Espectadores:", // spanish
		L"Spettatori:", // italian
		L"Widzowie:", // polish
		L"\u0417\u0440\u0438\u0442\u0435\u043B\u044F\u043C:", // russian
		L"Espectadores:", // brazilian
		L":\uFEE6\uFEF3\uFEAA\uFEEB\uFE8E\uFEB8\uFEE4\uFEDF\u0627", // arabic
		L"\u89C0\u6230\u8005:", // chinese
		L"\uAD00\uC804\uC790:", // korean
	},
	// CT_STATS_INCOME: $/min
	{
		L"$/min", // english
		L"$/Min.", // german
		L"$/min", // french
		L"$/min", // spanish
		L"$/min", // italian
		L"$/min", // polish
		L"$/\u043C\u0438\u043D", // russian
		L"$/min", // brazilian
		L"\uFE94\uFED8\uFEF4\uFED7\u062F/$", // arabic
		L"$/\u5206\u9418", // chinese
		L"$/\uBD84", // korean
	},
	// CT_STATS_KILLS: Kills
	{
		L"Kills", // english
		L"Absch\u00FCsse", // german
		L"D\u00E9truits", // french
		L"Destruidas", // spanish
		L"Distrutte", // italian
		L"Zniszczone", // polish
		L"\u0423\u0431\u0438\u0442\u043E", // russian
		L"Abates", // brazilian
		L"\u0629\uFEAE\u0651\uFEE3\uFEAA\uFEE4\uFEDF\u0627", // arabic
		L"\u64CA\u6BC0", // chinese
		L"\uACA9\uD30C", // korean
	},
	// CT_STATS_LOST: Lost
	{
		L"Lost", // english
		L"Verluste", // german
		L"Pertes", // french
		L"P\u00E9rdidas", // spanish
		L"Perdite", // italian
		L"Straty", // polish
		L"\u041F\u043E\u0442\u0435\u0440\u0438", // russian
		L"Perdas", // brazilian
		L"\uFEAE\uFE8B\uFE8E\uFEB4\uFEA8\uFEDF\u0627", // arabic
		L"\u640D\u5931", // chinese
		L"\uC190\uC2E4", // korean
	},
	// CT_STATS_SUPPLIES: Supplies
	{
		L"Supplies", // english
		L"Nachschub", // german
		L"Ressources", // french
		L"Recursos", // spanish
		L"Risorse", // italian
		L"Zasoby", // polish
		L"\u0420\u0435\u0441\u0443\u0440\u0441\u044B", // russian
		L"Recursos", // brazilian
		L"\u062F\u0631\u0627\uFEEE\uFEE4\uFEDF\u0627", // arabic
		L"\u8CC7\u6E90", // chinese
		L"\uC790\uC6D0", // korean
	},
	// CT_OBSERVER_TAB_HINT: Tab: watch the next player.
	{
		L"Tab: watch the next player.", // english
		L"Tab: dem n\u00E4chsten Spieler zusehen.", // german
		L"Tab\u00A0: regarder le joueur suivant.", // french
		L"Tab: ver al siguiente jugador.", // spanish
		L"Tab: guarda il giocatore successivo.", // italian
		L"Tab: ogl\u0105daj nast\u0119pnego gracza.", // polish
		L"Tab: \u0441\u043C\u043E\u0442\u0440\u0435\u0442\u044C \u0437\u0430 \u0441\u043B\u0435\u0434\u0443\u044E\u0449\u0438\u043C \u0438\u0433\u0440\u043E\u043A\u043E\u043C.", // russian
		L"Tab: assistir ao pr\u00F3ximo jogador.", // brazilian
		L".\uFEF2\uFEDF\uFE8E\uFE98\uFEDF\u0627 \uFE90\uFECB\uFEFC\uFEDF\u0627 \u0629\uFEAA\uFEEB\uFE8E\uFEB8\uFEE4\uFEDF Tab \uFEC2\uFED0\uFEBF\u0627", // arabic
		L"Tab\uFF1A\u89C0\u770B\u4E0B\u4E00\u4F4D\u73A9\u5BB6\u3002", // chinese
		L"Tab: \uB2E4\uC74C \uD50C\uB808\uC774\uC5B4 \uAD00\uC804", // korean
	},
	// CT_SUPERWEAPON_READY: Ready
	{
		L"Ready", // english
		L"Bereit", // german
		L"Pr\u00EAt", // french
		L"Listo", // spanish
		L"Pronto", // italian
		L"Gotowe", // polish
		L"\u0413\u043E\u0442\u043E\u0432\u043E", // russian
		L"Pronto", // brazilian
		L"\uFEB0\uFEEB\uFE8E\uFE9F", // arabic
		L"\u5C31\u7DD2", // chinese
		L"\uC900\uBE44 \uC644\uB8CC", // korean
	},
	// CT_SUPERWEAPONS_TITLE: SUPERWEAPONS  %d
	{
		L"SUPERWEAPONS  %d", // english
		L"SUPERWAFFEN  %d", // german
		L"SUPERARMES  %d", // french
		L"SUPERARMAS  %d", // spanish
		L"SUPERARMI  %d", // italian
		L"SUPERBRONIE  %d", // polish
		L"\u0421\u0423\u041F\u0415\u0420\u041E\u0420\u0423\u0416\u0418\u0415  %d", // russian
		L"SUPERARMAS  %d", // brazilian
		L"%d  \uFE94\uFED7\u0631\uFE8E\uFEA8\uFEDF\u0627 \uFE94\uFEA4\uFEE0\uFEB3\uFEF7\u0627", // arabic
		L"\u8D85\u7D1A\u6B66\u5668  %d", // chinese
		L"\uC288\uD37C\uBB34\uAE30  %d", // korean
	},
	// CT_SAVE_EXIT_ASKED: %ls asks to save and exit. Esc to agree.
	{
		L"%ls asks to save and exit. Esc to agree.", // english
		L"%ls m\u00F6chte speichern und beenden. Esc zum Zustimmen.", // german
		L"%ls demande de sauvegarder et quitter. \u00C9chap pour accepter.", // french
		L"%ls pide guardar y salir. Esc para aceptar.", // spanish
		L"%ls chiede di salvare e uscire. Esc per accettare.", // italian
		L"%ls prosi o zapis i wyj\u015Bcie. Esc, aby si\u0119 zgodzi\u0107.", // polish
		L"%ls \u043F\u0440\u0435\u0434\u043B\u0430\u0433\u0430\u0435\u0442 \u0441\u043E\u0445\u0440\u0430\u043D\u0438\u0442\u044C \u0438 \u0432\u044B\u0439\u0442\u0438. Esc \u2014 \u0447\u0442\u043E\u0431\u044B \u0441\u043E\u0433\u043B\u0430\u0441\u0438\u0442\u044C\u0441\u044F.", // russian
		L"%ls pede para salvar e sair. Esc para concordar.", // brazilian
		L".\uFE94\uFED8\uFED3\u0627\uFEEE\uFEE4\uFEE0\uFEDF Esc \uFEC2\uFED0\uFEBF\u0627 .\u062C\u0648\uFEAE\uFEA8\uFEDF\u0627\u0648 \uFEC6\uFED4\uFEA4\uFEDF\u0627 \uFE90\uFEE0\uFEC4\uFEF3 %ls", // arabic
		L"%ls \u8981\u6C42\u5132\u5B58\u4E26\u96E2\u958B\u3002\u6309 Esc \u540C\u610F\u3002", // chinese
		L"\uC800\uC7A5 \uD6C4 \uB098\uAC00\uAE30 \uC694\uCCAD: %ls. Esc\uB97C \uB20C\uB7EC \uB3D9\uC758\uD558\uC138\uC694.", // korean
	},
	// CT_PLAYBACK_VICTORY: Victory
	{
		L"Victory", // english
		L"Sieg", // german
		L"Victoire", // french
		L"Victoria", // spanish
		L"Vittoria", // italian
		L"Zwyci\u0119stwo", // polish
		L"\u041F\u043E\u0431\u0435\u0434\u0430", // russian
		L"Vit\u00F3ria", // brazilian
		L"\uFEAE\uFEBC\uFEE7", // arabic
		L"\u52DD\u5229", // chinese
		L"\uC2B9\uB9AC", // korean
	},
	// CT_PLAYBACK_DEFEAT: Defeat
	{
		L"Defeat", // english
		L"Niederlage", // german
		L"D\u00E9faite", // french
		L"Derrota", // spanish
		L"Sconfitta", // italian
		L"Pora\u017Cka", // polish
		L"\u041F\u043E\u0440\u0430\u0436\u0435\u043D\u0438\u0435", // russian
		L"Derrota", // brazilian
		L"\uFE94\uFEE4\uFEF3\uFEB0\uFEEB", // arabic
		L"\u5931\u6557", // chinese
		L"\uD328\uBC30", // korean
	},
	// CT_PLAYBACK_LOADING: Loading
	{
		L"Loading", // english
		L"Laden", // german
		L"Chargement", // french
		L"Cargando", // spanish
		L"Caricamento", // italian
		L"Wczytywanie", // polish
		L"\u0417\u0430\u0433\u0440\u0443\u0437\u043A\u0430", // russian
		L"Carregando", // brazilian
		L"\uFEDE\uFEF4\uFEE4\uFEA4\uFE97", // arabic
		L"\u8F09\u5165\u4E2D", // chinese
		L"\uBD88\uB7EC\uC624\uB294 \uC911", // korean
	},
};
