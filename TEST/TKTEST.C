/* TKTEST.C - banc de test de TABKEY.
 *
 * TKTEST [passages [graine]]
 *
 * Le programme appelle DOSKEY comme le fait COMMAND.COM (INT 2Fh, 4810h),
 * mais avec un clavier simule. On compare la ligne obtenue a la ligne
 * attendue, et on examine la memoire avant, pendant et apres.
 *
 * La meme graine rejoue exactement les memes frappes.
 */

#include <direct.h>
#include <dos.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys\types.h>
#include <sys\stat.h>

#define MAX_KEYS    400
#define MAX_BLOCKS  120         /* blocs memoire DOS                 */
#define MAX_HELD    60          /* blocs libres remplis d'un motif   */
#define PATTERN     0xA55A
#define STACK_FILL  0xCCCC
#define LINE_MAX    126         /* comme dans COMPLETE.C             */

/* Touches speciales dans les chaines de test */
#define TAB     "\t"
#define STAB    "\001"          /* Maj+TAB   */
#define LEFT    "\002"
#define CTRL_C  "\003"
#define UP      "\004"
#define BS      "\010"
#define ESC     "\033"

/* TKTOOLS.ASM */
int      readLine(char *buffer);
int      registersKept(int doskey);
int      residentSegment(void);
int      doskeySegment(void);
void     hookInt21(void);
void     unhookInt21(void);
unsigned peekWord(unsigned segment, unsigned offset);
void     pokeWord(unsigned segment, unsigned offset, unsigned value);
unsigned listOfLists(int wantSegment);
unsigned getDta(int wantSegment);
void     fillMemory(unsigned segment, unsigned paragraphs, unsigned value);
unsigned checkMemory(unsigned segment, unsigned paragraphs, unsigned value);

/* Lus par le clavier simule */
unsigned keyScript[MAX_KEYS];
unsigned keyCount = 0;
unsigned keyIndex = 0;
unsigned beeps = 0;

/* Photo de l'etat de DOS */
struct state {
    unsigned vectors[512];
    unsigned blockSegment[MAX_BLOCKS];
    unsigned blockOwner[MAX_BLOCKS];
    unsigned blockSize[MAX_BLOCKS];
    int      blockCount;
    int      chainOk;
    int      openFiles;
    unsigned psp;
};

static struct state before, installed, now;

static unsigned heldSegment[MAX_HELD], heldSize[MAX_HELD];
static int heldCount = 0;

static char programPath[_MAX_PATH];
static char lineBuffer[140];            /* taille, longueur, texte   */
static char *result = lineBuffer + 2;

static int  console, nul, logFile;
static long checks = 0, failures = 0;
static unsigned long seed;

static unsigned codeEnd, codeSum;       /* dans le TABKEY resident   */
static unsigned stackBottom, stackSize, stackUsed = 0;


/* ------------------------------------------------------------------ */
/* Affichage                                                          */
/* ------------------------------------------------------------------ */

static void report(char *format, ...)
{
    static char text[400];
    va_list arguments;
    union REGS r;
    int length;

    va_start(arguments, format);
    length = vsprintf(text, format, arguments);
    va_end(arguments);
    write(console, text, length);
    write(logFile, text, length);

    r.h.ah = 0x68;                      /* ecrit vraiment le journal */
    r.x.bx = logFile;
    intdos(&r, &r);
}

static int check(int ok, char *format, ...)
{
    static char text[400];
    va_list arguments;

    checks++;
    if (ok)
        return 1;
    failures++;
    if (failures <= 30) {
        va_start(arguments, format);
        vsprintf(text, format, arguments);
        va_end(arguments);
        report("  ECHEC : %s\r\n", text);
    }
    return 0;
}

static unsigned randomBelow(unsigned limit)
{
    seed = seed * 1103515245L + 12345L;
    return (unsigned)((seed >> 16) & 0x7FFF) % limit;
}


/* ------------------------------------------------------------------ */
/* Examen de la memoire                                               */
/* ------------------------------------------------------------------ */

static int umbLink(int link)            /* renvoie l'ancien etat */
{
    union REGS r;
    int old;

    r.x.ax = 0x5802;
    intdos(&r, &r);
    old = r.h.al;
    r.x.ax = 0x5803;
    r.x.bx = link;
    intdos(&r, &r);
    return old;
}

static unsigned currentPsp(void)
{
    union REGS r;

    r.h.ah = 0x62;
    intdos(&r, &r);
    return r.x.bx;
}

/* Nombre d'ouvertures en cours dans toute la machine (table SFT). Un
 * fichier partage par deux programmes compte deux fois. */
static int countOpenFiles(void)
{
    unsigned segment, offset, next, entries, i;
    int count;

    segment = listOfLists(1);
    offset = listOfLists(0) + 4;
    next = peekWord(segment, offset);
    segment = peekWord(segment, offset + 2);
    offset = next;
    count = 0;
    while (offset != 0xFFFF) {
        entries = peekWord(segment, offset + 4);
        for (i = 0; i < entries; i++)
            count += peekWord(segment, offset + 6 + i * 0x3B);
        next = peekWord(segment, offset);
        segment = peekWord(segment, offset + 2);
        offset = next;
    }
    return count;
}

static void photograph(struct state *s)
{
    unsigned i, block, owner, size, signature;
    int n, link;

    for (i = 0; i < 512; i++)
        s->vectors[i] = peekWord(0, i * 2);

    link = umbLink(1);
    s->chainOk = 0;
    n = 0;
    block = peekWord(listOfLists(1), listOfLists(0) - 2);
    while (n < MAX_BLOCKS) {
        signature = peekWord(block, 0) & 0xFF;
        owner = peekWord(block, 1);
        size = peekWord(block, 3);
        if (signature != 'M' && signature != 'Z')
            break;
        if (n > 0 && owner == 0 && s->blockOwner[n - 1] == 0
            && s->blockSegment[n - 1] + s->blockSize[n - 1] + 1 == block)
            s->blockSize[n - 1] += size + 1;    /* blocs libres voisins */
        else {
            s->blockSegment[n] = block;
            s->blockOwner[n] = owner;
            s->blockSize[n] = size;
            n++;
        }
        if (signature == 'Z') {
            s->chainOk = 1;
            break;
        }
        block += size + 1;
    }
    s->blockCount = n;
    umbLink(link);

    s->openFiles = countOpenFiles();
    s->psp = currentPsp();
}

static void compareStates(struct state *old, struct state *new, char *when)
{
    int i;

    check(new->chainOk, "%s : chaine des blocs memoire cassee", when);
    for (i = 0; i < 512; i += 2)
        if (old->vectors[i] != new->vectors[i]
            || old->vectors[i + 1] != new->vectors[i + 1])
            check(0, "%s : INT %02X a change", when, i / 2);

    if (check(old->blockCount == new->blockCount,
              "%s : %d blocs memoire au lieu de %d", when,
              new->blockCount, old->blockCount))
        for (i = 0; i < old->blockCount; i++)
            check(old->blockSegment[i] == new->blockSegment[i]
                  && old->blockOwner[i] == new->blockOwner[i]
                  && old->blockSize[i] == new->blockSize[i],
                  "%s : bloc memoire %04X different", when,
                  old->blockSegment[i]);

    check(old->openFiles == new->openFiles,
          "%s : %d fichiers ouverts au lieu de %d", when,
          new->openFiles, old->openFiles);
    check(old->psp == new->psp, "%s : le PSP courant a change", when);
}

/* Prend toute la memoire libre et la remplit d'un motif : une ecriture
 * hors de chez lui par TABKEY laissera une trace. */
static void holdFreeMemory(void)
{
    unsigned size, segment;
    int link;

    link = umbLink(1);
    heldCount = 0;
    while (heldCount < MAX_HELD) {
        if (_dos_allocmem(0xFFFF, &size) == 0 || size == 0)
            break;
        if (_dos_allocmem(size, &segment) != 0)
            break;
        heldSegment[heldCount] = segment;
        heldSize[heldCount] = size;
        heldCount++;
        fillMemory(segment, size, PATTERN);
    }
    umbLink(link);
}

static void checkFreeMemory(char *when)
{
    unsigned bad;
    int i;

    for (i = 0; i < heldCount; i++) {
        bad = checkMemory(heldSegment[i], heldSize[i], PATTERN);
        if (!check(bad == 0, "%s : memoire libre ecrasee en %04X:0000",
                   when, bad))
            fillMemory(heldSegment[i], heldSize[i], PATTERN);
    }
}

static void releaseFreeMemory(void)
{
    while (heldCount > 0)
        _dos_freemem(heldSegment[--heldCount]);
}

static unsigned sumCode(unsigned segment)
{
    unsigned sum, i;

    sum = 0;
    for (i = 0x100; i < codeEnd; i += 2)
        sum = (sum << 1 | sum >> 15) ^ peekWord(segment, i);
    return sum;
}

/* TABKEY marque le bas de sa pile par "TKSTACK", 0 puis sa taille.
 * Le code du resident se termine juste avant cette marque. */
static int findStack(unsigned segment)
{
    unsigned i;

    for (i = 0x100; i < 0x1000; i++)
        if (peekWord(segment, i) == 0x4B54              /* "TK" */
            && peekWord(segment, i + 2) == 0x5453       /* "ST" */
            && peekWord(segment, i + 4) == 0x4341       /* "AC" */
            && peekWord(segment, i + 6) == 0x004B) {    /* "K"  */
            codeEnd = i;
            stackBottom = i + 10;
            stackSize = peekWord(segment, i + 8);
            return 1;
        }
    return 0;
}

static void prepareResident(void)
{
    unsigned segment, i;

    segment = residentSegment();
    codeEnd = 0;
    if (!check(findStack(segment), "marque de pile introuvable"))
        return;
    for (i = 0; i < stackSize; i += 2)
        pokeWord(segment, stackBottom + i, STACK_FILL);
    codeSum = sumCode(segment);
}

static void checkResident(char *when)
{
    unsigned segment, i;

    segment = residentSegment();
    if (codeEnd == 0)
        return;
    check(sumCode(segment) == codeSum, "%s : code du resident modifie", when);
    check(peekWord(segment, codeEnd) == 0x4B54
          && peekWord(segment, codeEnd + 6) == 0x004B,
          "%s : la pile a deborde", when);
    i = 0;
    while (i < stackSize && peekWord(segment, stackBottom + i) == STACK_FILL)
        i += 2;
    if (stackSize - i > stackUsed)
        stackUsed = stackSize - i;
    check(i >= 64, "%s : il ne reste que %u octets de pile", when, i);
}


/* ------------------------------------------------------------------ */
/* Clavier simule                                                     */
/* ------------------------------------------------------------------ */

static unsigned toKey(char c)
{
    switch (c) {
    case '\001': return 0x0F00;         /* Maj+TAB       */
    case '\002': return 0x4B00;         /* gauche        */
    case '\003': return 0x2E03;         /* Ctrl+C        */
    case '\004': return 0x4800;         /* haut          */
    case '\010': return 0x0E08;
    case '\t':   return 0x0F09;
    case '\r':   return 0x1C0D;
    case '\033': return 0x011B;
    }
    return 0x1E00 | (unsigned char)c;
}

static void addKey(unsigned key)
{
    if (keyCount < MAX_KEYS)
        keyScript[keyCount++] = key;
}

/* Position et forme du curseur a l'ecran */
static void readCursor(unsigned *position, unsigned *shape)
{
    union REGS r;

    r.h.ah = 3;
    r.h.bh = 0;
    int86(0x10, &r, &r);
    *position = r.x.dx;
    *shape = r.x.cx;
}

static void restoreCursor(unsigned position, unsigned shape)
{
    union REGS r;

    r.h.ah = 2;
    r.h.bh = 0;
    r.x.dx = position;
    int86(0x10, &r, &r);
    r.h.ah = 1;
    r.x.cx = shape;
    int86(0x10, &r, &r);
}

/* Lance la saisie avec les touches de keyScript[] */
static int runKeys(void)
{
    unsigned position, shape;
    int status, length;

    keyIndex = 0;
    beeps = 0;
    memset(lineBuffer, 0, sizeof(lineBuffer));
    lineBuffer[0] = (char)0x80;
    lineBuffer[2] = '\r';
    /* DOSKEY ecrit dans NUL mais deplace le vrai curseur. Et si un Ctrl+C
     * l'interrompt apres Inser, il laisse le gros curseur de la refrappe,
     * meme sans TABKEY. On remet donc le curseur en etat. */
    readCursor(&position, &shape);
    dup2(nul, 1);
    status = readLine(lineBuffer);
    dup2(console, 1);
    restoreCursor(position, shape);
    length = status == 1 ? (unsigned char)lineBuffer[1] : 0;
    result[length] = 0;
    return status;
}

static int typeLine(char *text)
{
    keyCount = 0;
    while (*text)
        addKey(toKey(*text++));
    addKey(0x1C0D);
    return runKeys();
}

/* Rend lisibles les touches speciales, pour les messages */
static char *readable(char *text)
{
    static char shown[400];
    static char *keys[] = {
        "", "<MAJ+TAB>", "<GAUCHE>", "<CTRL+C>", "<HAUT>", "", "", "",
        "<RETOUR>", "<TAB>"
    };

    shown[0] = 0;
    for (; *text && strlen(shown) < 380; text++)
        if (*text > 0 && *text < 10)
            strcat(shown, keys[*text]);
        else if (*text == '\033')
            strcat(shown, "<ECHAP>");
        else
            strncat(shown, text, 1);
    return shown;
}

static void expect(char *typed, char *wanted, int wantedBeeps)
{
    int status;

    status = typeLine(typed);
    check(status == 1 && strcmp(result, wanted) == 0,
          "%s : obtenu \"%s\", attendu \"%s\"", readable(typed),
          result, wanted);
    check((int)beeps == wantedBeeps, "%s : %d bip(s) au lieu de %d",
          readable(typed), beeps, wantedBeeps);
}


/* ------------------------------------------------------------------ */
/* Fichiers de test                                                   */
/* ------------------------------------------------------------------ */

/* Dans l'ordre alphabetique, comme TABKEY doit les proposer */
static char *names[] = {
    "A.B", "ALPHA.TXT", "ALPINE.C", "BETA", "BETA.TXT", "EIGHTCHR.ABC",
    "EMPTY", "GAMMA", "READ#ME!.$$$", "RO.TXT", "SUB1", "SUB2", "UN-DEUX.X1",
    0
};

static int isDirectory(char *name)
{
    return strcmp(name, "EMPTY") == 0 || strncmp(name, "SUB", 3) == 0;
}

static void createFile(char *name)
{
    int handle;

    handle = open(name, O_CREAT | O_TRUNC | O_WRONLY, S_IREAD | S_IWRITE);
    if (handle >= 0)
        close(handle);
}

static int createFiles(void)
{
    int i;

    mkdir("TK$TEST");                   /* reste peut-etre d'un essai coupe */
    if (chdir("TK$TEST") != 0)
        return 0;
    /* a l'envers, pour que l'ordre du repertoire ne soit pas le bon */
    for (i = 12; i >= 0; i--)
        if (isDirectory(names[i]))
            mkdir(names[i]);
        else
            createFile(names[i]);
    createFile("SUB2\\DEEP.TXT");
    createFile("HIDDEN.TXT");
    _dos_setfileattr("HIDDEN.TXT", _A_HIDDEN);
    _dos_setfileattr("RO.TXT", _A_RDONLY);
    return 1;
}

static void deleteFiles(void)
{
    int i;

    _dos_setfileattr("HIDDEN.TXT", _A_NORMAL);
    _dos_setfileattr("RO.TXT", _A_NORMAL);
    remove("HIDDEN.TXT");
    remove("SUB2\\DEEP.TXT");
    for (i = 0; names[i]; i++)
        if (isDirectory(names[i]))
            rmdir(names[i]);
        else
            remove(names[i]);
    chdir("..");
    rmdir("TK$TEST");
}


/* ------------------------------------------------------------------ */
/* Installation                                                       */
/* ------------------------------------------------------------------ */

static int runTabkey(char *option)
{
    int status;

    dup2(nul, 1);
    status = spawnl(P_WAIT, programPath, programPath, option, NULL);
    dup2(console, 1);
    return status & 0xFF;               /* octet haut : 3 si resident */
}

static void runCommand(char *command)
{
    dup2(nul, 1);
    system(command);
    dup2(console, 1);
}

static void install(int high)
{
    static char command[_MAX_PATH + 4];

    if (high) {
        sprintf(command, "LH %s", programPath);
        runCommand(command);
    } else
        check(runTabkey(NULL) == 0, "installation refusee");
    check(residentSegment() != 0, "TABKEY n'est pas resident");
}

static void uninstall(void)
{
    check(runTabkey("/U") == 0, "desinstallation refusee");
    check(residentSegment() == 0, "TABKEY est encore resident");
    photograph(&now);
    compareStates(&before, &now, "apres /U");
}

static void testInstallation(int high)
{
    int segment, i;

    for (i = 0; i < 10; i++) {
        install(high);
        photograph(&installed);
        check(installed.chainOk, "chaine des blocs memoire cassee");
        check(installed.openFiles == before.openFiles,
              "installation : %d fichiers ouverts au lieu de %d",
              installed.openFiles, before.openFiles);

        segment = residentSegment();    /* installer deux fois : sans effet */
        check(runTabkey(NULL) == 0, "seconde installation : code d'erreur");
        check(residentSegment() == segment, "TABKEY installe deux fois");
        photograph(&now);
        compareStates(&installed, &now, "seconde installation");

        uninstall();
        check(runTabkey("/U") == 1, "/U accepte sans TABKEY en memoire");
        check(runTabkey("/X") == 1, "option inconnue acceptee");
        photograph(&now);
        compareStates(&before, &now, "apres un second /U");
    }
}

static void testForeignHook(void)
{
    install(0);
    photograph(&installed);
    hookInt21();
    check(runTabkey("/U") == 1, "/U accepte malgre un autre resident");
    check(residentSegment() != 0, "TABKEY retire malgre un autre resident");
    expect("DIR GA" TAB, "DIR GAMMA", 0);
    unhookInt21();
    photograph(&now);
    compareStates(&installed, &now, "apres un /U refuse");
    uninstall();
}


/* ------------------------------------------------------------------ */
/* Fonctionnalites                                                    */
/* ------------------------------------------------------------------ */

static void testFeatures(void)
{
    static char typed[140], wanted[140];
    unsigned dtaSegment, dtaOffset;
    int length, i;

    dtaSegment = getDta(1);
    dtaOffset = getDta(0);

    /* TAB et Maj+TAB, dans les deux sens et en faisant le tour */
    expect("DIR AL" TAB, "DIR ALPHA.TXT", 0);
    expect("DIR AL" TAB TAB, "DIR ALPINE.C", 0);
    expect("DIR AL" TAB TAB TAB, "DIR ALPHA.TXT", 0);
    expect("DIR AL" STAB, "DIR ALPINE.C", 0);
    expect("DIR AL" STAB STAB, "DIR ALPHA.TXT", 0);
    expect("DIR AL" TAB TAB STAB, "DIR ALPHA.TXT", 0);
    expect(TAB, "A.B", 0);
    expect("AL" TAB, "ALPHA.TXT", 0);
    expect("dir al" TAB, "dir ALPHA.TXT", 0);
    expect("DIR GA" TAB TAB TAB, "DIR GAMMA", 0);

    /* Extensions, jokers, noms de 8+3 caracteres, attributs */
    expect("DIR BE" TAB TAB, "DIR BETA.TXT", 0);
    expect("DIR BETA." TAB, "DIR BETA", 0);
    expect("DIR BETA.T" TAB, "DIR BETA.TXT", 0);
    expect("DIR *.C" TAB, "DIR ALPINE.C", 0);
    expect("DIR ?AMMA" TAB, "DIR GAMMA", 0);
    expect("DIR EIGHTCHR" TAB, "DIR EIGHTCHR.ABC", 0);
    expect("DIR READ" TAB, "DIR READ#ME!.$$$", 0);
    expect("DIR R" TAB TAB, "DIR RO.TXT", 0);
    expect("DIR HID" TAB, "DIR HID", 1);

    /* Repertoires */
    expect("DIR SUB2\\" TAB, "DIR SUB2\\DEEP.TXT", 0);
    expect("DIR .\\SUB2\\D" TAB, "DIR .\\SUB2\\DEEP.TXT", 0);
    expect("DIR EMPTY\\" TAB, "DIR EMPTY\\", 1);
    expect("DIR NOWHERE\\" TAB, "DIR NOWHERE\\", 1);
    expect("CD S" TAB TAB, "CD SUB2", 0);
    expect("  chdir S" TAB, "  chdir SUB1", 0);
    expect("RD E" TAB, "RD EMPTY", 0);
    expect("MD S" TAB, "MD SUB1", 0);
    expect("CD.\\S" TAB, "CD.\\SUB1", 0);
    expect("CD AL" TAB, "CD AL", 1);
    expect("CD .." TAB, "CD ..", 1);
    expect("CDX AL" TAB, "CDX ALPHA.TXT", 0);

    /* Plusieurs mots, separateurs, options */
    expect("COPY AL" TAB " GA" TAB, "COPY ALPHA.TXT GAMMA", 0);
    expect("COPY GA" TAB "+RO" TAB, "COPY GAMMA+RO.TXT", 0);
    expect("MORE<GA" TAB, "MORE<GAMMA", 0);
    expect("DIR /W" TAB, "DIR /W", 1);
    expect("DIR ZZZ" TAB, "DIR ZZZ", 1);

    /* Au milieu de la ligne, et entre deux TAB */
    expect("DIR AL X" LEFT LEFT TAB, "DIR ALPHA.TXT X", 0);
    expect("DIR AL X" LEFT LEFT TAB TAB, "DIR ALPINE.C X", 0);
    expect("DIR AL" TAB BS TAB, "DIR ALPHA.TXT", 0);
    expect("DIR AL" TAB " " BS TAB TAB, "DIR ALPHA.TXT", 0);
    expect("DIR AL" TAB ESC "DIR GA" TAB, "DIR GAMMA", 0);
    expect("DIR ZZZ" TAB BS BS BS "GA" TAB, "DIR GAMMA", 1);

    /* DOSKEY : historique et macros */
    expect("DIR GA" TAB, "DIR GAMMA", 0);
    expect(UP, "DIR GAMMA", 0);
    typeLine("TKMACRO AL" TAB);
    keyCount = 0;
    runKeys();
    check(strcmp(result, "ECHO ALPHA.TXT") == 0,
          "macro DOSKEY : \"%s\"", result);

    /* Lignes pleines : LINE_MAX caracteres, pas un de plus */
    for (i = 0; i < 2; i++) {
        length = LINE_MAX - 9 + i;      /* 9 : "ALPHA.TXT" */
        memset(typed, 'x', length);
        memcpy(typed, "REM ", 4);
        typed[length - 1] = ' ';
        strcpy(typed + length, "AL");
        strcpy(wanted, typed);
        if (i == 0)
            strcpy(wanted + length, "ALPHA.TXT");
        strcat(typed, TAB);
        expect(typed, wanted, i);
    }

    /* Le plus long remplacement possible : un seul mot de 124 lettres */
    memset(typed, 'x', 124);
    strcpy(typed + 124, TAB);
    typeLine(typed);
    check(strlen(result) == 124, "mot de 124 lettres : %d", strlen(result));

    /* Lecteur inexistant : ni message, ni blocage */
    expect("DIR Z:\\X" TAB, "DIR Z:\\X", 1);

    check(getDta(1) == dtaSegment && getDta(0) == dtaOffset,
          "la DTA a change");
}

static void testCtrlC(void)
{
    int i;

    for (i = 0; i < 5; i++) {
        /* Pendant que TABKEY "tape" le nom */
        check(typeLine("DIR AL" TAB CTRL_C) == -1, "Ctrl+C ignore");
        expect("X", "X", 0);
        check(typeLine("DIR READ" TAB TAB CTRL_C) == -1, "Ctrl+C ignore");
        expect("DIR GA" TAB, "DIR GAMMA", 0);
        /* Pendant une frappe ordinaire, puis TAB tout de suite */
        check(typeLine("DIR AL" CTRL_C) == -1, "Ctrl+C ignore");
        expect(TAB, "A.B", 0);
    }
}

static void testRegisters(void)
{
    static unsigned keys[] = { 0x1E41, 0x0F09, 0x0F00, 0x4B00 };
    int i, k, doskey;

    doskey = doskeySegment();
    for (i = 0; i < 4; i++) {
        keyCount = 0;
        keyIndex = 0;
        addKey(keys[i]);
        for (k = 0; k < 20; k++)        /* la touche, puis sa suite */
            check(registersKept(doskey), "registres perdus, touche %04X",
                  keys[i]);
    }
    expect("X", "X", 0);
}

/* Un lecteur de disquettes vide : INT 24h ne doit pas remonter */
static void testEmptyDrive(void)
{
    expect("DIR A:\\ZZQX" TAB, "DIR A:\\ZZQX", 1);
    /* S'il n'y a qu'un lecteur, DOS ne doit pas reclamer la disquette B: */
    expect("DIR B:\\ZZQX" TAB, "DIR B:\\ZZQX", 1);
    expect("DIR GA" TAB, "DIR GAMMA", 0);
}


/* ------------------------------------------------------------------ */
/* Hasard                                                             */
/* ------------------------------------------------------------------ */

static int matches(char *name, char *prefix, int length)
{
    if (strnicmp(name, prefix, length) == 0)
        return 1;
    /* "BETA." designe aussi le fichier BETA, sans extension */
    return length > 0 && prefix[length - 1] == '.'
           && (int)strlen(name) == length - 1
           && strnicmp(name, prefix, length - 1) == 0;
}

/* Un debut de nom et des TAB au hasard. Le resultat est calcule ici,
 * d'une autre facon que dans COMPLETE.C. */
static void testRandomNames(int rounds)
{
    static char *commands[] = { "DIR ", "TYPE ", "CD ", "COPY X+", "" };
    static char typed[80], wanted[80];
    char *command, *name, *list[14];
    int onlyDirectories, length, count, position, tabs, i, step, end;

    while (rounds-- > 0) {
        i = randomBelow(5);
        command = commands[i];
        onlyDirectories = (i == 2);
        name = names[randomBelow(13)];
        length = randomBelow(strlen(name) + 1);

        strcpy(typed, command);
        strncat(typed, name, length);
        if (randomBelow(2))
            strlwr(typed);
        strcpy(wanted, typed);

        count = 0;
        for (i = 0; names[i]; i++)
            if (matches(names[i], name, length)
                && (!onlyDirectories || isDirectory(names[i])))
                list[count++] = names[i];

        tabs = 1 + randomBelow(8);
        position = 0;
        end = strlen(typed);
        for (i = 0; i < tabs; i++) {
            step = randomBelow(3) ? 1 : -1;
            typed[end++] = (char)(step == 1 ? '\t' : '\001');
            if (i == 0)
                position = step == 1 ? 0 : count - 1;
            else if (count)
                position = (position + step + count) % count;
        }
        typed[end] = 0;
        if (count)
            strcpy(wanted + strlen(command), list[position]);
        expect(typed, wanted, count ? 0 : tabs);
    }
}

/* Le singe tape n'importe quoi. On ne connait pas le resultat, mais il
 * ne doit rien casser, et la saisie suivante doit etre normale. */
static void testMonkey(int lines)
{
    static char common[] = "ABEGRSU.\\:*?/ +=;<>|\"$cdx1~%";
    static unsigned special[] = {
        0x4B00, 0x4D00, 0x4800, 0x5000, 0x4700, 0x4F00,     /* fleches... */
        0x5200, 0x5300, 0x4900, 0x5100,                     /* Inser...   */
        0x3B00, 0x3C00, 0x3D00, 0x3E00, 0x3F00, 0x4000,     /* F1 a F6    */
        0x4100, 0x4200, 0x4300, 0x7300, 0x7400, 0x7500,     /* F7 a F9    */
        0x7700, 0x0E08, 0x0E08, 0x011B, 0x1414, 0x1C0D
    };
    int length, i, dice;

    while (lines-- > 0) {
        keyCount = 0;
        length = 1 + randomBelow(300);
        for (i = 0; i < length; i++) {
            dice = randomBelow(100);
            if (dice < 25)
                addKey(0x0F09);
            else if (dice < 35)
                addKey(0x0F00);
            else if (dice < 36)
                addKey(0x2E03);                             /* Ctrl+C */
            else if (dice < 55)
                addKey(special[randomBelow(28)]);
            else if (dice < 60)
                addKey(0x1E00 | (128 + randomBelow(128)));  /* accents */
            else
                addKey(0x1E00 | common[randomBelow(sizeof(common) - 1)]);
        }
        runKeys();
        check(strlen(result) <= 127, "singe : ligne trop longue");
        if (lines % 10 == 0) {
            /* Ctrl+T a pu mettre des commandes en attente dans DOSKEY : il
             * les rend une a une, sans lire de touche */
            do
                typeLine(ESC ESC);
            while (keyIndex == 0);
            expect("DIR GA" TAB, "DIR GAMMA", 0);
        }
    }
}


/* ------------------------------------------------------------------ */

static void onePass(int high)
{
    report(" installation");
    testInstallation(high);
    testForeignHook();

    install(high);
    photograph(&installed);
    prepareResident();
    holdFreeMemory();

    report(", fonctions");
    testFeatures();
    testRegisters();
    checkResident("fonctions");
    checkFreeMemory("fonctions");

    report(", Ctrl+C");
    testCtrlC();
    checkResident("Ctrl+C");
    checkFreeMemory("Ctrl+C");

    report(", noms au hasard");
    testRandomNames(300);
    checkResident("noms au hasard");
    checkFreeMemory("noms au hasard");

    report(", singe");
    testMonkey(200);
    testFeatures();                     /* tout marche encore ? */
    checkResident("singe");
    checkFreeMemory("singe");

    releaseFreeMemory();
    photograph(&now);
    compareStates(&installed, &now, "apres usage");
    uninstall();
    expect("A" TAB "B", "A\tB", 0);     /* TAB redevient ordinaire */
    report(".\r\n");
}

int main(int argc, char **argv)
{
    int passes, pass;

    passes = argc > 1 ? atoi(argv[1]) : 3;
    seed = argc > 2 ? (unsigned long)atol(argv[2]) : 1L;

    if (doskeySegment() == 0) {
        printf("Chargez DOSKEY avant TKTEST.\n");
        return 2;
    }
    if (residentSegment() != 0) {
        printf("Retirez d'abord TABKEY : TABKEY /U\n");
        return 2;
    }
    if (_fullpath(programPath, "..\\TABKEY.COM", _MAX_PATH) == NULL
        || access(programPath, 0) != 0) {
        printf("..\\TABKEY.COM introuvable.\n");
        return 2;
    }

    console = dup(1);
    nul = open("NUL", O_WRONLY);
    logFile = open("TKTEST.LOG", O_CREAT | O_TRUNC | O_WRONLY | O_BINARY,
                   S_IREAD | S_IWRITE);
    if (!createFiles()) {
        report("Impossible de creer le repertoire TK$TEST.\r\n");
        return 2;
    }
    runCommand("DOSKEY /INSERT TKMACRO=ECHO $1");

    report("TKTEST : %d passage(s), graine %ld\r\n", passes, seed);
    runTabkey(NULL);                    /* un tour a blanc */
    runTabkey("/U");
    expect("A", "A", 0);
    photograph(&before);
    check(before.chainOk, "chaine des blocs memoire cassee au depart");

    for (pass = 1; pass <= passes; pass++) {
        report("%3d %s :", pass, pass % 2 ? "bas " : "haut");
        onePass(pass % 2 == 0);
    }

    install(0);
    testEmptyDrive();
    uninstall();

    keyCount = 0;                       /* Alt+F7 : vide l'historique */
    addKey(0x6E00);
    addKey(0x1C0D);
    runKeys();
    runCommand("DOSKEY TKMACRO=");
    deleteFiles();

    report("Pile de TABKEY : %u octets utilises sur %u\r\n",
           stackUsed, stackSize);
    report("%ld verifications, %ld echec(s)\r\n", checks, failures);
    report(failures ? "*** ECHEC ***\r\n" : "*** TOUT EST BON ***\r\n");
    return failures ? 1 : 0;
}
