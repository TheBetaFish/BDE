/* SPDX-License-Identifier: 0BSD */
/* What is printed on the keyboards of many countries. See keys.h for how it's
 * written. The rows begin with the key under Esc, with Q, with A, and with the one
 * between Shift and Z, which not every keyboard has. The key next to Enter is the
 * last one of A's row, wherever it is. */
#include "keys.h"

/* Accents that wait for a letter */
#define GRAVE	"\xcc\x80"
#define ACUTE	"\xcc\x81"
#define HAT	"\xcc\x82"
#define TILDE	"\xcc\x83"
#define BOWL	"\xcc\x86"
#define DOT	"\xcc\x87"
#define DOTS	"\xcc\x88"
#define RING	"\xcc\x8a"
#define ACUTES	"\xcc\x8b"
#define CARON	"\xcc\x8c"
#define CEDILLA	"\xcc\xa7"
#define OGONEK	"\xcc\xa8"
#define NO	"\x01"		/* nothing */

#define US_TOP	"`~ 1! 2@ 3# 4$ 5% 6^ 7& 8* 9( 0) -_ =+"
#define US_UP	"q w e r t y u i o p [{ ]}"
#define US_HOME	"a s d f g h j k l ;: '\" \\|"
#define US_LOW	"\\| z x c v b n m ,< .> /?"

const struct layout layouts[] = {
	{ "us", "English (US)", "us", "EN", US_TOP, US_UP, US_HOME, US_LOW,
	    false },
	{ "us-intl", "English (US, with accents)", "us.intl.acc", "EN",
	    GRAVE TILDE " 1!¡¹ 2@² 3#³ 4$¤£ 5%€ 6" HAT "¼ 7&½ 8*¾ 9(‘ 0)’ "
	    "-_¥ =+×÷",
	    "qQäÄ wWåÅ eEéÉ rR® tTþÞ yYüÜ uUúÚ iIíÍ oOóÓ pPöÖ [{« ]}»",
	    "aAáÁ sSß§ dDðÐ f g h j k lLøØ ;:¶° " ACUTE DOTS "´¨ \\|¬¦",
	    "\\| zZæÆ x cC©¢ v b nNñÑ mMµ ,<çÇ .> /?¿", true },
	{ "uk", "English (UK)", "uk", "EN",
	    "`¬¦ 1! 2\" 3£ 4$€ 5% 6^ 7& 8* 9( 0) -_ =+",
	    "q w eEéÉ r t y uUúÚ iIíÍ oOóÓ p [{ ]}",
	    "aAáÁ s d f g h j k l ;: '@ #~",
	    "\\| z x c v b n m ,< .> /?", false },
	{ "dvorak", "English (Dvorak)", "us.dvorak", "EN",
	    "`~ 1! 2@ 3# 4$ 5% 6^ 7& 8* 9( 0) [{ ]}",
	    "'\" ,< .> p y f g c r l /? =+",
	    "a o e u i d h t n s -_ \\|",
	    "\\| ;: q j k x b m w v z", false },
	{ "colemak", "English (Colemak)", "colemak.acc", "EN", US_TOP,
	    "q w f p g j l u y ;: [{ ]}",
	    "a r s t d h n e i o '\" \\|",
	    "\\| z x c v b k m ,< .> /?", false },
	{ "be", "Belgian", "be", "BE",
	    "²³ &1| é2@ \"3# '4 (5 §6^ è7 !8 ç9{ à0} )° -_",
	    "a z eE€ r t y u i o p " HAT DOTS "[ $*]",
	    "q s d f g h j k l m ù%´ µ£`",
	    "<>\\ w x c v b n ,? ;. :/ =+~", false },
	{ "br", "Brazilian", "br", "BR",
	    "'\" 1!¹ 2@² 3#³ 4$£ 5%¢ 6" DOTS "¬ 7& 8* 9( 0) -_ =+§",
	    "qQ/ wW? eE€ r t y u i o p " ACUTE GRAVE " [{ª",
	    "a s d f g h j k l ç " TILDE HAT " ]}º",
	    "\\| z x c v b n m ,< .> ;: /?°", false },
	{ "ca", "Canadian (French)", "ca-fr", "CA",
	    "#|\\ 1!± 2\"@ 3/£ 4$¢ 5%¤ 6?¬ 7&¦ 8*² 9(³ 0)¼ -_½ =+¾",
	    "q w e r t y u i oO§ pP¶ " HAT HAT "[ " CEDILLA DOTS "]",
	    "a s d f g h j k l ;:~ " GRAVE GRAVE "{ <>}",
	    "«»° z x c v b n mMµ ,'¯ .. éÉ´", false },
	{ "hr", "Croatian, Serbian (Latin), Slovenian", "hr", "HR",
	    CEDILLA DOTS " 1!~ 2\"" CARON " 3#" HAT " 4$" BOWL " 5%" RING
	    " 6&" OGONEK " 7/` 8(" DOT " 9)" ACUTE " 0=" ACUTES " '?" DOTS
	    " +*" CEDILLA,
	    "qQ\\ wW| eE€ r t z u i o p šŠ÷ đĐ×",
	    "a s d fF[ gG] h j kKł lLŁ č ćĆß žŽ¤",
	    "<> y x c vV@ bB{ nN} mM§ ,; .: -_", false },
	{ "cz", "Czech", "cz", "CZ",
	    ";" RING " +1~ ě2" CARON " š3" HAT " č4" BOWL " ř5" RING " ž6"
	    OGONEK " ý7` á8" DOT " í9" ACUTE " é0" ACUTES " =%" DOTS " " ACUTE
	    CARON CEDILLA,
	    "qQ\\ wW| eE€ r t z u i o p ú/÷ )(×",
	    "a sSđ dDĐ fF[ gG] h j kKł lLŁ ů\"$ §!ß " DOTS "'¤",
	    "\\| y xX# cC& vV@ bB{ nN} m ,?< .:> -_*", false },
	{ "dk", "Danish", "dk", "DK",
	    "½§ 1! 2\"@ 3#£ 4¤$ 5%€ 6& 7/{ 8([ 9)] 0=} +? " ACUTE GRAVE "|",
	    "q w eE€ r t y u i o p å " DOTS HAT TILDE,
	    "a s d f g h j k l æ ø '*",
	    "<>\\ z x c v b n mMµ ,; .: -_", false },
	{ "ee", "Estonian", "ee", "EE",
	    CARON TILDE " 1! 2\"@ 3#£ 4¤$ 5% 6& 7/{ 8([ 9)] 0=} +?\\ " ACUTE
	    GRAVE,
	    "q w eE€ r t y u i o p ü õÕ§",
	    "a sSšŠ d f g h j k l ö äÄ^ '*½",
	    "<>| zZžŽ x c v b n m ,; .: -_", false },
	{ "fr", "French", "fr", "FR",
	    "² &1 é2~ \"3# '4{ (5[ -6| è7` _8\\ ç9^ à0@ )°] =+}",
	    "a z eE€ r t y u i o p " HAT DOTS " $£¤",
	    "q s d f g h j k l m ù% *µ",
	    "<> w x c v b n ,? ;. :/ !§", false },
	{ "de", "German", "de", "DE",
	    HAT "° 1! 2\"² 3§³ 4$ 5% 6& 7/{ 8([ 9)] 0=} ß?\\ẞ " ACUTE GRAVE,
	    "qQ@ w eE€ r t z u i o p ü +*~",
	    "a s d f g h j k l ö ä #'",
	    "<>| y x c v b n mMµ ,; .: -_", false },
	{ "gr", "Greek", "gr", "ΕΛ", US_TOP,
	    ";: ς΅ εΕ€ ρ τ υ θ ι ο π [{« ]}»",
	    "α σ δ φ γ η ξ κ λ " ACUTE DOTS " '\" \\|",
	    "<> ζ χ ψ ω β ν μ ,< .> /?", false },
	{ "hu", "Hungarian", "hu.102", "HU",
	    "0§ 1'~ 2\"" CARON " 3+" HAT " 4!" BOWL " 5%" RING " 6/" OGONEK
	    " 7=` 8(" DOT " 9)" ACUTE " öÖ" ACUTES " üÜ" DOTS " óÓ" CEDILLA,
	    "qQ\\ wW| eEÄ r t z uU€ iIÍ o p őŐ÷ úÚ×",
	    "aAä sSđ dDĐ fF[ gG] h jJí kKł lLŁ éÉ$ áÁß űŰ¤",
	    "íÍ< yY> xX# cC& vV@ bB{ nN} m ,?; .:> -_*", false },
	{ "is", "Icelandic", "is", "IS",
	    RING DOTS " 1! 2\" 3# 4$ 5%€ 6& 7/{ 8([ 9)] 0=} öÖ\\ -_",
	    "qQ@ w eE€ r t y u i o p ð '?~",
	    "a s d f g h j k l æ " ACUTE "'" HAT " +*`",
	    "<>| z x c v b n mMµ ,; .: þ", false },
	{ "it", "Italian", "it", "IT",
	    "\\| 1! 2\" 3£ 4$ 5% 6& 7/ 8( 9) 0= '?` ì^~",
	    "q w eE€ r t y u i o p èé[{ +*]}",
	    "a s d f g h j k l òç@ à°# ù§",
	    "<> z x c v b n m ,; .: -_", false },
	{ "jp", "Japanese (Latin letters)", "jp", "JP",
	    "`~ 1! 2\" 3# 4$ 5% 6& 7' 8( 9) 0 -= ^~",
	    "q w e r t y u i o p @` [{",
	    "a s d f g h j k l ;+ :* ]}",
	    "\\| z x c v b n m ,< .> /? \\_ \\|", false },
	{ "latam", "Latin American", "latinamerican", "ES",
	    "|°¬ 1! 2\" 3# 4$ 5% 6& 7/ 8( 9) 0= '?\\ ¿¡",
	    "qQ@ w eE€ r t y u i o p " ACUTE DOTS " +*~",
	    "a s d f g h j k l ñ {[^ }]`",
	    "<> z x c v b n m ,; .: -_", false },
	{ "lv", "Latvian", "us", "LV", US_TOP,
	    "q w eEēĒ rRŗŖ t y uUūŪ iIīĪ oOõÕ p [{ ]}",
	    "aAāĀ sSšŠ d f gGģĢ h j kKķĶ lLļĻ ;: '\" \\|",
	    "\\| zZžŽ x cCčČ v b nNņŅ m ,< .> /?", false },
	{ "lt", "Lithuanian", "lt", "LT",
	    "`~ ąĄ1! čČ2@ ęĘ3# ėĖ4$ įĮ5% šŠ6^ ųŲ7& ūŪ8* 9( 0) -_ žŽ=+",
	    "q w eE€ r t y u i o p [{ ]}", US_HOME, US_LOW, false },
	{ "no", "Norwegian", "no", "NO",
	    "|§ 1! 2\"@ 3#£ 4¤$ 5%€ 6& 7/{ 8([ 9)] 0=} +? \\" GRAVE ACUTE,
	    "q w eE€ r t y u i o p å " DOTS HAT TILDE,
	    "a s d f g h j k l ø æ '*",
	    "<> z x c v b n mMµ ,; .: -_", false },
	{ "pl", "Polish", "pl", "PL", US_TOP,
	    "q w eEęĘ r t y uU€ i oOóÓ p [{ ]}",
	    "aAąĄ sSśŚ d f g h j k lLłŁ ;: '\" \\|",
	    "\\| zZżŻ xXźŹ cCćĆ v b nNńŃ m ,< .> /?", false },
	{ "pt", "Portuguese", "pt", "PT",
	    "\\| 1! 2\"@ 3#£ 4$§ 5%€ 6& 7/{ 8([ 9)] 0=} '? «»",
	    "q w eE€ r t y u i o p +*" DOTS " " ACUTE GRAVE "]",
	    "a s d f g h j k l ç ºª " TILDE HAT,
	    "<>\\ z x c v b n m ,; .: -_", false },
	{ "ro", "Romanian", "us", "RO",
	    "„”` 1! 2@ 3# 4$ 5% 6^ 7& 8* 9( 0) -_– =+±",
	    "q w eE€ r tTțȚ y u i o p ăĂ[{ îÎ]}",
	    "a sSß dDđĐ f g h j k lLłŁ șȘ;: țȚ'\" âÂ\\|",
	    "\\| z x cC© v b n m ,;< .:> /?", false },
	{ "ru", "Russian", "ru.win", "РУ",
	    "ё 1! 2\" 3№ 4; 5% 6: 7? 8* 9( 0) -_ =+",
	    "й ц у к е н г ш щ з х ъ",
	    "ф ы в а п р о л д ж э \\/",
	    "/| я ч с м и т ь б ю .,", false },
	{ "rs", "Serbian (Cyrillic)", "us", "СР",
	    "`~ 1! 2\" 3# 4$ 5% 6& 7/ 8( 9) 0= '? +*",
	    "љ њ еЕ€ р т з у и о п ш ђ",
	    "а с д ф г х ј к л ч ћ ж",
	    "<> ѕ џ ц в б н м ,; .: -_", false },
	{ "sk", "Slovak", "sk", "SK",
	    ";" RING " +1~ ľ2" CARON " š3" HAT " č4" BOWL " ť5" RING " ž6"
	    OGONEK " ý7` á8" DOT " í9" ACUTE " é0" ACUTES " =%" DOTS " " ACUTE
	    CARON CEDILLA,
	    "qQ\\ wW| eE€ r t z u i o pP' ú/÷ ä(×",
	    "a sSđ dDĐ fF[ gG] h j kKł lLŁ ô\"$ §!ß ň)¤",
	    "&*< yY> xX# cC& vV@ bB{ nN} m ,?< .:> -_*", false },
	{ "es", "Spanish", "es", "ES",
	    "ºª\\ 1!| 2\"@ 3·# 4$~ 5%€ 6&¬ 7/ 8( 9) 0= '? ¡¿",
	    "q w eE€ r t y u i o p " GRAVE HAT "[ +*]",
	    "a s d f g h j k l ñ " ACUTE DOTS "{ çÇ}",
	    "<> z x c v b n m ,; .: -_", false },
	{ "se", "Swedish, Finnish", "se", "SE",
	    "§½ 1! 2\"@ 3#£ 4¤$ 5%€ 6& 7/{ 8([ 9)] 0=} +?\\ " ACUTE GRAVE,
	    "q w eE€ r t y u i o p å " DOTS HAT TILDE,
	    "a s d f g h j k l ö ä '*",
	    "<>| z x c v b n mMµ ,; .: -_", false },
	{ "ch", "Swiss (German)", "ch", "CH",
	    "§° 1+¦ 2\"@ 3*# 4ç° 5%§ 6&¬ 7/| 8(¢ 9) 0= '?" ACUTE " " HAT
	    GRAVE TILDE,
	    "q w eE€ r t z u i o p üè[ " DOTS "!]",
	    "a s d f g h j k l öé äà{ $£}",
	    "<>\\ y x c v b n m ,; .: -_", false },
	{ "ch-fr", "Swiss (French)", "ch-fr", "CH",
	    "§° 1+¦ 2\"@ 3*# 4ç° 5%§ 6&¬ 7/| 8(¢ 9) 0= '?" ACUTE " " HAT
	    GRAVE TILDE,
	    "q w eE€ r t z u i o p èü[ " DOTS "!]",
	    "a s d f g h j k l éö àä{ $£}",
	    "<>\\ y x c v b n m ,; .: -_", false },
	{ "tr", "Turkish", "tr", "TR",
	    "\"é< 1!> 2'£ 3" HAT "# 4+$ 5%½ 6& 7/{ 8([ 9)] 0=} *?\\ -_|",
	    "qQ@ w eE€ r t y u ıI o p ğĞ" DOTS " üÜ" TILDE,
	    "aAæÆ sSß d f g h j k l şŞ" ACUTE " iİ ,;" GRAVE,
	    "<>| z x c v b n m ö ç .:", false },
	{ "ua", "Ukrainian", "ua", "УК",
	    "'₴’ 1! 2\" 3№ 4; 5% 6: 7? 8* 9( 0) -_ =+",
	    "й ц у к е н гГґҐ ш щ з х ї",
	    "ф і в а п р о л д ж є \\/",
	    "ґ я ч с м и т ь б ю .,", false },
};
const int nlayouts = sizeof(layouts) / sizeof(*layouts);
