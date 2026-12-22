/* vi:ts=4:sw=4
 *
 * VIM - Vi IMproved		by Bram Moolenaar
 *
 * Read the file "credits.txt" for a list of people who contributed.
 * Read the file "uganda.txt" for copying and usage conditions.
 */
/*
 *
 * term.c: functions for controlling the terminal
 *
 * primitive termcap support for Amiga and MSDOS included
 *
 * NOTE: padding and variable substitution is not performed,
 * when compiling without TERMCAP, we use tputs() and tgoto() dummies.
 */

#include "vim.h"
#include "globals.h"
#include "param.h"
#include "proto.h"
#ifdef KANJI
#include "kanji.h"
#endif
#ifdef TERMCAP
# ifdef linux
#  include <termcap.h>
#  if 0		/* only required for old versions, it's now in termcap.h */
    typedef int (*outfuntype) (int);
#  endif
#  define TPUTSFUNCAST
# else
#  define TPUTSFUNCAST
#  if defined(AMIGA) || defined(MSDOS)	/* DOSGEN */
#   include "proto/termlib.pro"
#  endif
# endif
#endif

static void parse_builtin_tcap __ARGS((Tcarr *tc, char_u *s));

/*
 * Builtin_tcaps must always contain DFLT_TCAP as the first entry!
 * DFLT_TCAP is used, when no terminal is specified with -T option or $TERM.
 * The entries are compact, therefore they normally are included even when
 * TERMCAP is defined.
 * When TERMCAP is defined, the builtin entries can be accessed with
 * "builtin_amiga", "builtin_ansi", "builtin_debug", etc.
 */
static char_u *builtin_tcaps[] =
{
#ifndef NO_BUILTIN_TCAPS
  (char_u *)DFLT_TCAP,		/* almost allways included */
# if !defined(UNIX) && (defined(ALL_BUILTIN_TCAPS) || defined(SOME_BUILTIN_TCAPS))
  (char_u *)ANSI_TCAP,		/* default for unix */
# endif
# if !defined(AMIGA) && (defined(ALL_BUILTIN_TCAPS) || defined(SOME_BUILTIN_TCAPS))
  (char_u *)AMIGA_TCAP,		/* default for amiga */
# endif
# if !defined(MSDOS) && (defined(ALL_BUILTIN_TCAPS) || defined(SOME_BUILTIN_TCAPS))
  (char_u *)PCTERM_TCAP,		/* default for MSdos */
# endif
# if defined(MSDOS) || defined(ALL_BUILTIN_TCAPS)
  (char_u *)PCANSI_TCAP,
# endif
# if !defined(ATARI) && defined(ALL_BUILTIN_TCAPS)
  (char_u *)ATARI_TCAP,		/* default for Atari */
# endif
# if defined(UNIX) || defined(ALL_BUILTIN_TCAPS) || defined(SOME_BUILTIN_TCAPS)
  (char_u *)XTERM_TCAP,		/* always included on unix */
# endif
# ifdef ALL_BUILTIN_TCAPS
  (char_u *)VT52_TCAP,
# endif
# if defined(DEBUG) || defined(ALL_BUILTIN_TCAPS)
  (char_u *)DEBUG_TCAP,		/* always included when debugging */
# endif
#else /* NO_BUILTIN_TCAPS */
  (char_u *)DUMB_TCAP,		/* minimal termcap, used when everything else fails */
#endif /* NO_BUILTIN_TCAPS */
  NULL,
};

/*
 * Term_strings contains currently used terminal strings.
 * It is initialized with the default values by parse_builtin_tcap().
 * The values can be changed by setting the parameter with the same name.
 */
Tcarr term_strings;

/*
 * Parsing of the builtin termcap entries.
 * The terminal's name is not set, as this is already done in termcapinit().
 * Chop builtin termcaps, string entries are already '\0' terminated.
 * not yet implemented:
 *   boolean entries could be empty strings;
 *   numeric entries would need a flag (e.g. high bit of the skip byte),
 *   so that parse_builtin_tcap can handle them.
 */
	static void
parse_builtin_tcap(Tcarr *tc, char_u *s)
{
	char_u **p = &tc->t_name;

	p++;
	for (;;)
    {
		while (*s++)
			;
		p += *s++;
		if (!*s)
			return;
		*p++ = s;
    }
}

#ifdef TERMCAP
# ifndef linux		/* included in <termlib.h> */
#  ifndef AMIGA		/* included in proto/termlib.pro */
/* Without a declaration the return value of tgoto() is taken for an int, and
 * on a 64 bit machine that loses half of the pointer. Linux gets these from
 * <termcap.h> above. */
char			*tgoto __ARGS((char *, int, int));
int				tgetent __ARGS((char *, char *));
int				tgetnum __ARGS((char *));
char			*tgetstr __ARGS((char *, char **));
int				tgetflag __ARGS((char *));
int				tputs __ARGS((char *, int, int (*)(int)));
#  endif /* AMIGA */
#  ifndef hpux
extern short	ospeed;
#  endif
# endif /* linux */
# ifndef hpux
char		*UP, *BC, PC;		/* should be extern, but some don't have them */
# endif
#endif /* TERMCAP */

/* The area argument is where tgetstr() puts the string and it is a char **
 * everywhere this builds: in the declaration above, in Linux's <termcap.h>,
 * and in the BSDs' curses. It used to be cast to char * for everything but
 * Linux and MSDOS, which was a cast to the wrong type against a declaration
 * in this very file -- gcc warned, and clang, which FreeBSD builds with,
 * stops. */
#define TGETSTR(s, p)	(char_u *)tgetstr((s), (char **)(p))

	void
set_term(char_u *term)
{
	char_u **p = builtin_tcaps;
#ifdef TERMCAP
	int builtin = 0;
#endif
	int width = 0, height = 0;

#ifdef NT
	if (GuiWin)
	{
		term = *p;
		builtin = 1;
	}
	else
#endif
	if (!STRNCMP(term, "builtin_", (size_t)8))
	{
		term += 8;
#ifdef TERMCAP
		builtin = 1;
#endif
	}
#if !defined(notdef) && defined(TERMCAP)	/* debug */
	else if (STRCMP(term, "pcbios") == 0)
	{
		term = *p;
		builtin = 1;
	}
	else if (*p == term)
	{
		builtin = 1;
	}
#endif
#ifdef TERMCAP
	else
	{
		char_u			*p;
		static char_u	tstrbuf[TBUFSZ];
		char_u			tbuf[TBUFSZ];
		char_u			*tp = tstrbuf;
		int				i;

		i = tgetent(tbuf, term);
		if (i == -1)
		{
			EMSG("Cannot open termcap file");
			builtin = 1;
		}
		else if (i == 0)
		{
			EMSG("terminal entry not found");
			builtin = 1;
		}
		else
		{
			clear_termparam();		/* clear old parameters */
		/* output strings */
			T_EL = TGETSTR("ce", &tp);
			T_IL = TGETSTR("al", &tp);
			T_CIL = TGETSTR("AL", &tp);
			T_DL = TGETSTR("dl", &tp);
			T_CDL = TGETSTR("DL", &tp);
			T_CS = TGETSTR("cs", &tp);
			T_ED = TGETSTR("cl", &tp);
#ifndef __FreeBSD__ /* by Satoshi TAOKA */
			T_CI = TGETSTR("vi", &tp);
#endif
			T_CV = TGETSTR("ve", &tp);
			T_CVV = TGETSTR("vs", &tp);
			T_TP = TGETSTR("me", &tp);
			T_TI = TGETSTR("mr", &tp);
			T_TB = TGETSTR("md", &tp);
			T_SE = TGETSTR("se", &tp);
			T_SO = TGETSTR("so", &tp);
			T_CM = TGETSTR("cm", &tp);
			T_SR = TGETSTR("sr", &tp);
			T_CRI = TGETSTR("RI", &tp);
			T_VB = TGETSTR("vb", &tp);
			T_KS = TGETSTR("ks", &tp);
			T_KE = TGETSTR("ke", &tp);
			T_TS = TGETSTR("ti", &tp);
			T_TE = TGETSTR("te", &tp);
#if defined(FEPCTRL) && !defined(MSDOS)
			T_US = TGETSTR("us", &tp);		/* underline on  */
			T_UE = TGETSTR("ue", &tp);		/* underline off */
			T_FB = TGETSTR("Fb", &tp);		/* FEP force on  */
			T_FQ = TGETSTR("Fq", &tp);		/* FEP force off */
#endif

		/* key codes */
			term_strings.t_ku = TGETSTR("ku", &tp);
			term_strings.t_kd = TGETSTR("kd", &tp);
			term_strings.t_kl = TGETSTR("kl", &tp);
				/* if cursor-left == backspace, ignore it (televideo 925) */
			if (term_strings.t_kl != NULL && *term_strings.t_kl == Ctrl('H'))
				term_strings.t_kl = NULL;
			term_strings.t_kr = TGETSTR("kr", &tp);
			/* term_strings.t_sku = TGETSTR("", &tp); termcap code unknown */
			/* term_strings.t_skd = TGETSTR("", &tp); termcap code unknown */
#ifdef ARCHIE
            /* Termcap code made up! */
            term_strings.t_sku = tgetstr("su", &tp);
            term_strings.t_skd = tgetstr("sd", &tp);
#else
            term_strings.t_sku = NULL;
            term_strings.t_skd = NULL;
#endif
#if defined(UNIX) && !defined(notdef)
			if (term_strings.t_sku == NULL)
			{
				term_strings.t_sku = TGETSTR("kP", &tp);
				term_strings.t_skd = TGETSTR("kN", &tp);
			}
			if (term_strings.t_sku == NULL)
			{
				term_strings.t_sku = TGETSTR("kR", &tp);
				term_strings.t_skd = TGETSTR("kF", &tp);
			}
#endif
			term_strings.t_skl = TGETSTR("#4", &tp);
			term_strings.t_skr = TGETSTR("%i", &tp);
			term_strings.t_f1 = TGETSTR("k1", &tp);
			term_strings.t_f2 = TGETSTR("k2", &tp);
			term_strings.t_f3 = TGETSTR("k3", &tp);
			term_strings.t_f4 = TGETSTR("k4", &tp);
			term_strings.t_f5 = TGETSTR("k5", &tp);
			term_strings.t_f6 = TGETSTR("k6", &tp);
			term_strings.t_f7 = TGETSTR("k7", &tp);
			term_strings.t_f8 = TGETSTR("k8", &tp);
			term_strings.t_f9 = TGETSTR("k9", &tp);
			term_strings.t_f10 = TGETSTR("k;", &tp);
			term_strings.t_sf1 = TGETSTR("F1", &tp);	/* really function keys 11-20 */
			term_strings.t_sf2 = TGETSTR("F2", &tp);
			term_strings.t_sf3 = TGETSTR("F3", &tp);
			term_strings.t_sf4 = TGETSTR("F4", &tp);
			term_strings.t_sf5 = TGETSTR("F5", &tp);
			term_strings.t_sf6 = TGETSTR("F6", &tp);
			term_strings.t_sf7 = TGETSTR("F7", &tp);
			term_strings.t_sf8 = TGETSTR("F8", &tp);
			term_strings.t_sf9 = TGETSTR("F9", &tp);
			term_strings.t_sf10 = TGETSTR("FA", &tp);
			term_strings.t_help = TGETSTR("%1", &tp);
			term_strings.t_undo = TGETSTR("&8", &tp);

			height = tgetnum("li");
			width = tgetnum("co");

			T_MS = tgetflag("ms") ? (char_u *)"yes" : (char_u *)NULL;

# ifndef hpux
			BC = (char *)TGETSTR("bc", &tp);
			UP = (char *)TGETSTR("up", &tp);
			p = TGETSTR("pc", &tp);
			if (p)
				PC = *p;
			ospeed = 0;
# endif
		}
	}
	if (builtin)
#endif
	{
		while (*p && STRCMP(term, *p))
			p++;
		if (!*p)
		{
#ifdef notdef	/* ken */
			fprintf(stderr, "'%s' not builtin. Available terminals are:\r\n", term);
			for (p = builtin_tcaps; *p; p++)
#  ifdef TERMCAP
				fprintf(stderr, "\tbuiltin_%s\r\n", *p);
#  else
				fprintf(stderr, "\t%s\r\n", *p);
#  endif
			if (!starting)		/* when user typed :set term=xxx, quit here */
			{
				wait_return(TRUE);
				return;
			}
			sleep(2);
			fprintf(stderr, "defaulting to '%s'\r\n", *builtin_tcaps);
			sleep(2);
#endif
			p = builtin_tcaps;
			free(term_strings.t_name);
			term_strings.t_name = strsave(term = *p);
		}
		clear_termparam();		/* clear old parameters */
		parse_builtin_tcap(&term_strings, *p);
	}
/*
 * special: There is no info in the termcap about whether the cursor positioning
 * is relative to the start of the screen or to the start of the scrolling region.
 * We just guess here. Only msdos pcterm is known to do it relative.
 */
	if (STRCMP(term, "pcterm") == 0)
		T_CSC = (char_u *)"yes";
	else
		T_CSC = NULL;

#if defined(AMIGA) || defined(MSDOS)
		/* DFLT_TCAP indicates that it is the machine console. */
	if (STRCMP(term, *builtin_tcaps))
		term_console = FALSE;
	else
	{
		term_console = TRUE;
# ifdef AMIGA
		win_resize_on();		/* enable window resizing reports */
# endif
	}
#endif
	ttest(TRUE);
		/* display initial screen after ttest() checking. jw. */
	if (width <= 0 || height <= 0)
    {
		/* termcap failed to report size */
		/* set defaults, in case mch_get_winsize also fails */
		width = 80;
#ifdef MSDOS
		height = 25;		/* console is often 25 lines */
#else
		height = 24;		/* most terminals are 24 lines */
#endif
	}
	set_winsize(width, height, FALSE);	/* may change Rows */
}

#if defined(TERMCAP) && (defined(UNIX) || defined(MSDOS))	/* DOSGEN */
/*
 * Get Columns and Rows from the termcap. Used after a window signal if the
 * ioctl() fails. It doesn't make sense to call tgetent each time if the "co"
 * and "li" entries never change. But this may happen on some systems.
 */
	void
getlinecol(void)
{
	char_u			tbuf[TBUFSZ];

	if (term_strings.t_name != NULL && tgetent(tbuf, term_strings.t_name) > 0)
	{
		if (Columns == 0)
			Columns = tgetnum("co");
		if (Rows == 0)
			Rows = tgetnum("li");
	}
}
#endif

static char_u *tltoa __PARMS((unsigned long));

	static char_u *
tltoa(unsigned long i)
{
	static char_u buf[16];
	char_u		*p;

	p = buf + 15;
	*p = '\0';
	do
	{
		--p;
		*p = i % 10 + '0';
		i /= 10;
    }
	while (i > 0 && p > buf);
	return p;
}

#ifndef TERMCAP

/*
 * minimal tgoto() implementation.
 * no padding and we only parse for %i %d and %+char
 */

	char *
tgoto(char *cm, int x, int y)
{
	static char buf[30];
	char *p, *s, *e;

	if (!cm)
		return "OOPS";
	e = buf + 29;
	for (s = buf; s < e && *cm; cm++)
    {
		if (*cm != '%')
        {
			*s++ = *cm;
			continue;
		}
		switch (*++cm)
        {
		case 'd':
			p = (char *)tltoa((unsigned long)y);
			y = x;
			while (*p)
				*s++ = *p++;
			break;
		case 'i':
			x++;
			y++;
			break;
		case '+':
			*s++ = (char)(*++cm + y);
			y = x;
			break;
        case '%':
			*s++ = *cm;
			break;
		default:
			return "OOPS";
		}
    }
	*s = '\0';
	return buf;
}

#endif /* TERMCAP */

/*
 * Termcapinit is called from main() to initialize the terminal.
 * The optional argument is given with the -T command line option.
 */
	void
termcapinit(char_u *term)
{
	if (!term)
		term = vimgetenv((char_u *)"TERM");
	if (!term || !*term)
		term = *builtin_tcaps;
	term_strings.t_name = strsave(term);
	set_term(term);
}

/*
 * the number of calls to mch_write is reduced by using the buffer "outbuf"
 */
#undef BSIZE			/* hpux has BSIZE in sys/param.h */
#define BSIZE	2048
static char_u			outbuf[BSIZE+1+1];
static int				bpos = 0;		/* number of chars in outbuf */

/*
 * flushbuf(): flush the output buffer
 */
	void
flushbuf(void)
{
	if (bpos != 0)
	{
#ifdef KANJI
		/*
		 * The screen is written in the internal encoding, which is UTF-8, so a
		 * terminal that wants anything else needs a conversion here.
		 *
		 * The Win32 GUI is not a terminal and 'jmask's display code has nothing
		 * to say about it: mch_write() reads this stream as UTF-8 -- see what it
		 * says about v_col and byte counts in winjnt.c -- and the text itself is
		 * drawn from the screen array with ExtTextOutW, not from these bytes.
		 * Folding them into the display code first cost a conversion on every
		 * flush and turned everything outside the code page into '?', which is
		 * what left mch_write() counting bytes for columns of characters that
		 * were no longer there.
		 */
		if (JP_DISP != JP_UTF8
#ifdef NT
				&& !GuiWin
#endif
									)
		{
			char_u *tmpptr;

			outbuf[bpos] = NUL;
			tmpptr = kanjiconvsto(outbuf, JP_DISP, TRUE);
			if (tmpptr != NULL)
			{
				mch_write(tmpptr, STRLEN(tmpptr));
				free(tmpptr);
			}
		}
		else
#endif
		mch_write(outbuf, bpos);
		bpos = 0;
	}
}

/*
 * outchar(c): put a character into the output buffer.
 *			   Flush it if it becomes full.
 */
/*
 * Return type and argument are int, so that this can be handed to tputs()
 * without a cast: termcap declares its third argument as int (*)(int), and
 * calling through a mismatched function pointer is undefined.
 */
	int
outchar(int c)
{
#ifdef UNIX
	if (c == '\n')		/* turn LF into CR-LF (CRMOD does not seem to do this) */
		outchar('\r');
#endif

	outbuf[bpos] = c;

#ifndef KANJI
	if (p_nb)			/* for testing: unbuffered screen output (not for MSDOS) */
		mch_write(outbuf, 1);
	else
#endif
		++bpos;

	if (bpos >= BSIZE)
		flushbuf();
	return 0;
}

#ifdef KANJI
/*
 * outchar2(c1, c2): put a character into the output buffer for KANJI.
 *					 Flush it if it becomes full.
 */
	void
outchar2(unsigned c1, unsigned c2)
{
	outbuf[bpos++] = c1;
	outbuf[bpos++] = c2;

	if (bpos >= BSIZE)
		flushbuf();
}
#endif

/*
 * a never-padding outstr.
 * use this whenever you don't want to run the string through tputs.
 * tputs above is harmless, but tputs from the termcap library 
 * is likely to strip off leading digits, that it mistakes for padding
 * information. (jw)
 */
	void
outstrn(char_u *s)
{
	if (bpos > BSIZE - 20)		/* avoid terminal strings being split up */
		flushbuf();
	while (*s)
		outchar(*s++);
}

/*
 * outstr(s): put a string character at a time into the output buffer.
 * If TERMCAP is defined use the termcap parser. (jw)
 */
	void
outstr(char_u *s)
{
	if (bpos > BSIZE - 20)		/* avoid terminal strings being split up */
		flushbuf();
	if (s)
#if defined(TERMCAP) && !(defined(linux) && defined(NCURSES_BUG))
		tputs(s, 1, TPUTSFUNCAST outchar);
#else
		while (*s)
			outchar(*s++);
#endif
#ifdef NT
	if (GuiWin)
		flushbuf();
#endif
}

/* 
 * cursor positioning using termcap parser. (jw)
 */
	void
windgoto(int row, int col)
{
	OUTSTR(tgoto((char *)T_CM, col, row));
}

/*
 * Set cursor to current position.
 * Should be optimized for minimal terminal output.
 */

	void
setcursor(void)
{
	if (!RedrawingDisabled)
		windgoto(curwin->w_winpos + curwin->w_row, curwin->w_col);
}

	void
ttest(int pairs)
{
	char buf[70];
	char *s = "terminal capability %s required.\n";
	char *t = NULL;

  /* hard requirements */
	if (!T_ED || !*T_ED)	/* erase display */
		t = "cl";
	if (!T_CM || !*T_CM)	/* cursor motion */
		t = "cm";

	if (t)
    {
    	sprintf(buf, s, t);
    	EMSG(buf);
    }

/*
 * if "cs" defined, use a scroll region, it's faster.
 */
	if (T_CS && *T_CS != NUL)
		scroll_region = TRUE;
	else
		scroll_region = FALSE;

	if (pairs)
	{
	  /* optional pairs */
			/* TP goes to normal mode for TI (invert) and TB (bold) */
		if ((!T_TP || !*T_TP))
			T_TP = T_TI = T_TB = NULL;
		if ((!T_SO || !*T_SO) ^ (!T_SE || !*T_SE))
			T_SO = T_SE = NULL;
			/* T_CV is needed even though T_CI is not defined */
		if ((!T_CV || !*T_CV))
			T_CI = NULL;
			/* if 'mr' or 'me' is not defined use 'so' and 'se' */
		if (T_TP == NULL || *T_TP == NUL)
		{
			T_TP = T_SE;
			T_TI = T_SO;
			T_TB = T_SO;
		}
			/* if 'so' or 'se' is not defined use 'mr' and 'me' */
		if (T_SO == NULL || *T_SO == NUL)
		{
			T_SE = T_TP;
			if (T_TI == NULL)
				T_SO = T_TB;
			else
				T_SO = T_TI;
		}
#if defined(FEPCTRL) && !defined(MSDOS)
		if (T_UE == NULL || *T_UE == NUL)
			T_US = NULL;
		if (T_FQ == NULL || *T_FQ == NUL)
			T_FB = NULL;
#endif
	}
}

/*
 * inchar() - get one character from
 *		1. a scriptfile
 *		2. the keyboard
 *
 *  As much characters as we can get (upto 'maxlen') are put in buf and
 *  NUL terminated (buffer length must be 'maxlen' + 1).
 *
 *	If we got an interrupt all input is read until none is available.
 *
 *  If time == 0  there is no waiting for the char.
 *  If time == n  we wait for n msec for a character to arrive.
 *  If time == -1 we wait forever for a character to arrive.
 *
 *  Return the number of obtained characters.
 */

	int
inchar(char_u *buf, int maxlen, int time)
{
	int				len;
	int				retesc = FALSE;		/* return ESC with gotint */
	int 			c;
	int				i;
#ifdef KANJI
	char			*top;
	static int		kanji = JP_ASCII;
	static int		tmplen = 0;
	static char		tmp[IOSIZE];
	static char		round[5] = "";
#endif

	if (time == -1 || time > 100)	/* flush output before waiting */
	{
		cursor_on();
		flushbuf();
	}
	did_outofmem_msg = FALSE;	/* display out of memory message (again) */

/*
 * first try script file
 *	If interrupted: Stop reading script files.
 */
retry:
	if (scriptin[curscript] != NULL)
	{
		if (got_int || (c = getc(scriptin[curscript])) < 0)	/* reached EOF */
		{
				/* when reading script file is interrupted, return an ESC to
									get back to normal mode */
			if (got_int)
				retesc = TRUE;
			fclose(scriptin[curscript]);
			scriptin[curscript] = NULL;
			if (curscript > 0)
				--curscript;
			goto retry;		/* may read other script if this one was nested */
		}
		if (c == 0)
			c = K_ZERO;		/* replace ^@ with special code */
		*buf++ = c;
		*buf = NUL;
		return 1;
	}

/*
 * If we got an interrupt, skip all previously typed characters and
 * return TRUE if quit reading script file.
 */
	if (got_int)			/* skip typed characters */
	{
		while (GetChars(buf, maxlen, T_PEEK))
			;
#ifdef KANJI
		kanji = JP_ASCII;
		tmplen = round[0] = 0;
#endif
		return retesc;
	}
#ifdef KANJI
	if (tmplen)	/* flush buffer 'tmp' */
	{
		if (tmplen < maxlen)
		{
			len = tmplen;
			memmove(buf, tmp, len);
			tmplen = 0;
		}
		else
		{
			len = maxlen;
			memmove(buf, tmp, len);
			tmplen -= len;
			memmove(tmp, tmp + len, tmplen);
		}
		return len;
	}

	if (round[0])
	{
		int newlen;

		len = strlen(round);
		/* GetChars() reserves a byte for a two-byte key code, so a caller
		 * passing a tiny maxlen (e.g. ESC peek with maxlen == 2) cannot fit
		 * the rest of the split character; leave it in round[] for next time. */
		if (maxlen <= len + 1)
		{
			*buf = NUL;
			return 0;
		}
		memmove(buf, round, len);
		newlen = GetChars(buf + len, maxlen - len, (int)p_tm);
		len += newlen;
		if (newlen == 0)
		{
			/*
			 * The rest of the character did not arrive in time. Leave
			 * the fragment in 'round' and report no input: returning
			 * the raw bytes here bypassed conversion and put an
			 * incomplete character into the buffer (issue #94). The
			 * bytes already copied to buf[] have to be erased again --
			 * vgetorpeek() measures pending input with STRLEN().
			 */
			*buf = NUL;
			return 0;
		}
		round[0] = NUL;
	}
	else
	{
		len = GetChars(buf, maxlen, time);
	}
	top = buf;
#else
	len = GetChars(buf, maxlen, time);
#endif

	for (i = len; --i >= 0; ++buf)
		if (*buf == 0)
			*(char_u *)buf = K_ZERO;		/* replace ^@ with special code */
	*buf = NUL;								/* add trailing NUL */
#ifdef KANJI
	/*
	 * The Win32 GUI is a Unicode window and hands us UTF-8 (see WM_CHAR in
	 * winjnt.c), whatever 'jmask' says the key code is; that setting still
	 * describes the console.
	 *
	 * keyconvsfrom() rather than kanjiconvsfrom(): what arrives here is not
	 * all text. A special key is reported by the machine-dependent input code
	 * as K_NUL followed by a key code byte (those pairs are the termcap key
	 * entries in term.h) and CTRL-@ as K_ZERO, and check_termcode() matches
	 * them further up. Neither byte is a character, so plain conversion
	 * replaced each with '?' -- which is what the cursor keys inserted instead
	 * of moving, in every mode. "-s" script input returns above without being
	 * converted at all, which is why the test suites never saw it.
	 */
#if defined(NT)
	tmplen = keyconvsfrom(top, len, tmp, IOSIZE, round,
							GuiWin ? JP_UTF8 : JP_KEY, &kanji);
#else
	tmplen = keyconvsfrom(top, len, tmp, IOSIZE, round, JP_KEY, &kanji);
#endif
	if (tmplen < 0)						/* no room: drop what was typed */
		tmplen = 0;

	if (tmplen > maxlen)
	{
		len = maxlen;
		tmplen -= len;
		memmove(top, tmp, maxlen);
		memmove(tmp, tmp + len, tmplen);
	}
	else
	{
		len = tmplen;
		tmplen = 0;
		memmove(top, tmp, len);
	}

	top[len] = NUL;
#endif
	return len;
}

/*
 * Check if buf[] begins with a terminal key code.
 * Return 0 for no match, -1 for partial match, > 0 for full match.
 * With a match the replacement code is put in buf[0], the match is
 * removed and the number characters in buf is returned.
 *
 * Note: should always be called with buf == typestr!
 */
	int
check_termcode(char_u *buf)
{
	char_u 	**p;
	int		slen;
	int		len;

	len = STRLEN(buf);
	for (p = (char_u **)&term_strings.t_ku; p != (char_u **)&term_strings.t_undo + 1; ++p)
	{
		if (*p == NULL || (slen = STRLEN(*p)) == 0)		/* empty entry */
			continue;
		if (STRNCMP(*p, buf, (size_t)(slen > len ? len : slen)) == 0)
		{
			if (len >= slen)		/* got the complete sequence */
			{
				len -= slen;
					/* remove matched chars, taking care of noremap */
#ifdef KANJI
# ifdef MSDOS
				if (p == (char_u **)&term_strings.t_del)
				{
					del_typestr(slen - 1);
					buf[0] = DEL;
					return(len + 1);
				}
				else
# endif
				{
					del_typestr(slen - 2);
					buf[0] = K_SPECIAL;
					buf[1] = (K_UARROW & 0xff)
										+ (p - (char_u**)&term_strings.t_ku);
					return(len + 2);
				}
#else
				del_typestr(slen - 1);
					/* this relies on the Key numbers to be consecutive! */
				buf[0] = K_UARROW + (p - (char_u **)&term_strings.t_ku);
				return (len + 1);
#endif
			}
			return -1;				/* got a partial sequence */
		}
	}
	return 0;						/* no match found */
}

/*
 * outnum - output a (big) number fast
 */
	void
outnum(long n)
{
	OUTSTRN(tltoa((unsigned long)n));
}
 
	void
check_winsize(void)
{
	if (Columns < MIN_COLUMNS)
		Columns = MIN_COLUMNS;
	else if (Columns > MAX_COLUMNS)
		Columns = MAX_COLUMNS;
	if (Rows < MIN_ROWS + 1)	/* need room for one window and command line */
		Rows = MIN_ROWS + 1;
	screen_new_rows();			/* may need to update window sizes */
}

/*
 * set window size
 * If 'mustset' is TRUE, we must set Rows and Columns, do not get real
 * window size (this is used for the :win command).
 * If 'mustset' is FALSE, we may try to get the real window size and if
 * it fails use 'width' and 'height'.
 */
	void
set_winsize(int width, int height, int mustset)
{
	int 		tmp;

	if (width < 0 || height < 0)	/* just checking... */
		return;

	if (State == HITRETURN || State == SETWSIZE)	/* postpone the resizing */
	{
		State = SETWSIZE;
		return;
	}
	screenclear();
#ifdef AMIGA
	flushbuf(); 		/* must do this before mch_get_winsize for some obscure reason */
#endif /* AMIGA */
	if (mustset || mch_get_winsize() == FAIL)
	{
		Rows = height;
		Columns = width;
		check_winsize();		/* always check, to get p_scroll right */
		mch_set_winsize();
	}
	else
		check_winsize();		/* always check, to get p_scroll right */
	if (State == HELP)
		(void)redrawhelp();
	else if (!starting)
	{
		tmp = RedrawingDisabled;
		RedrawingDisabled = FALSE;
		comp_Botline_all();
		updateScreen(CURSUPD);
		RedrawingDisabled = tmp;
		if (State == CMDLINE)
			redrawcmdline();
		else
			setcursor();
	}
	flushbuf();
}

	void
settmode(int raw)
{
	static int		oldraw = FALSE;

	if (oldraw == raw)		/* skip if already in desired mode */
		return;
	oldraw = raw;

	mch_settmode(raw);	/* machine specific function */
}

	void
starttermcap(void)
{
	outstr(T_TS);	/* start termcap mode */
	outstr(T_KS);	/* start "keypad transmit" mode */
	flushbuf();
	termcap_active = TRUE;
}

	void
stoptermcap(void)
{
	outstr(T_KE);	/* stop "keypad transmit" mode */
	flushbuf();
	termcap_active = FALSE;
	cursor_on();	/* just in case it is still off */
	outstr(T_TE);	/* stop termcap mode */
}

/*
 * enable cursor, unless in Visual mode or no inversion possible
 */
static int cursor_is_off = FALSE;

	void
cursor_on(void)
{
	if (cursor_is_off && (!VIsual.lnum || highlight == NULL))
	{
		outstr(T_CV);
		cursor_is_off = FALSE;
	}
}

	void
cursor_off(void)
{
	if (!cursor_is_off)
		outstr(T_CI);			/* disable cursor */
	cursor_is_off = TRUE;
}

/*
 * set scrolling region for window 'wp'
 */
	void
scroll_region_set(WIN *wp)
{
	OUTSTR(tgoto((char *)T_CS, wp->w_winpos + wp->w_height - 1, wp->w_winpos));
}

/*
 * reset scrolling region to the whole screen
 */
	void
scroll_region_reset(void)
{
	OUTSTR(tgoto((char *)T_CS, (int)Rows - 1, 0));
}
