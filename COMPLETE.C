/* COMPLETE.C - trouve le nom a proposer et le "tape" pour DOSKEY.
 *
 * Quand on appuie sur TAB, TABKEY.ASM recopie la ligne de DOSKEY dans
 * line[], puis appelle completeWord(). On range alors dans keys[] les
 * touches que DOSKEY va croire tapees au clavier : des retours arriere
 * pour effacer le debut du nom, puis le nom complet.
 *
 * Aucune bibliotheque C ici : ce code reste en memoire.
 */

#define LINE_MAX   126          /* longueur maximale acceptee par DOSKEY */
#define NAME_SIZE  13           /* "AUTOEXEC.BAT" + zero final           */
#define DIRECTORY  0x10         /* attribut "repertoire"                 */
#define BACKSPACE  8

/* Fournis par TABKEY.ASM */
extern char line[];             /* la ligne de commande         */
extern int  lineLength;
extern int  cursor;             /* position du curseur (0 = debut) */
extern char foundName[];        /* dernier fichier trouve       */
extern char foundAttribute;

int  findFirst(char *pattern);  /* 1 si un fichier est trouve   */
int  findNext(void);
int  isPhantomDrive(char letter);
void beep(void);

/* Lus par TABKEY.ASM */
char keys[160] = { 0 };         /* touches a donner a DOSKEY    */
int  keyCount = 0;
int  cycling = 0;               /* 1 : le TAB precedent a complete un nom */

/* Ce qu'on retient d'un TAB a l'autre */
static char pattern[132] = { 0 };       /* ex. "C:\DOS\ED*.*"   */
static char current[NAME_SIZE] = { 0 }; /* nom affiche          */
static int  nameStart = 0;              /* sa position dans line[] */
static int  expectedCursor = 0;
static int  directoriesOnly = 0;

static char *directoryCommands[] = {
    "CD", "CHDIR", "MD", "MKDIR", "RD", "RMDIR", 0
};


static int contains(char *set, char c)
{
    while (*set)
        if (*set++ == c)
            return 1;
    return 0;
}

static char upper(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 'a' + 'A') : c;
}

static int compareNames(char *a, char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

static void copyName(char *to, char *from)
{
    while ((*to++ = *from++) != 0)
        ;
}

/* Si la ligne commence par CD, MD, RD..., renvoie la position qui suit
 * la commande, sinon 0. Reconnait aussi "CD\DOS", sans espace. */
static int skipDirectoryCommand(void)
{
    char **command;
    char *name;
    int begin, i;

    begin = 0;
    while (begin < cursor && line[begin] == ' ')
        begin++;

    for (command = directoryCommands; *command; command++) {
        i = begin;
        for (name = *command; *name && i < cursor; name++) {
            if (upper(line[i]) != *name)
                break;
            i++;
        }
        if (*name == 0 && i < cursor && contains(" \t\\.", line[i]))
            return i;
    }
    return 0;
}

/* Decoupe le mot place avant le curseur et prepare pattern[].
 * Renvoie 0 s'il n'y a rien a completer. */
static int preparePattern(void)
{
    int start, i, n, hasDot, afterCommand;
    char *end;

    start = cursor;
    while (start > 0 && !contains(" \t,;=+<>|", line[start - 1]))
        start--;

    afterCommand = skipDirectoryCommand();
    directoriesOnly = (afterCommand > 0);
    if (start < afterCommand)
        start = afterCommand;

    nameStart = start;
    hasDot = 0;
    n = 0;
    for (i = start; i < cursor; i++) {
        if (line[i] == '/')             /* une option, pas un fichier */
            return 0;
        if (line[i] == '\\' || line[i] == ':') {
            nameStart = i + 1;
            hasDot = 0;
        } else if (line[i] == '.')
            hasDot = 1;
        pattern[n++] = line[i];
    }

    end = hasDot ? "*" : "*.*";
    copyName(pattern + n, end);
    current[0] = 0;
    if (pattern[1] == ':' && isPhantomDrive(pattern[0]))
        return 0;
    return 1;
}

/* Cherche le nom qui suit current[] dans l'ordre alphabetique (step = 1)
 * ou qui le precede (step = -1). Arrive au bout, on repart de l'autre
 * cote. Un seul parcours du repertoire suffit. */
static int findNeighbour(int step)
{
    static char best[NAME_SIZE] = { 0 };    /* le plus proche voisin */
    static char first[NAME_SIZE] = { 0 };   /* le premier de tous    */
    int found;

    best[0] = 0;
    first[0] = 0;

    for (found = findFirst(pattern); found; found = findNext()) {
        if (foundName[0] == '.')            /* "." et ".." */
            continue;
        if (directoriesOnly && !(foundAttribute & DIRECTORY))
            continue;

        if (first[0] == 0 || compareNames(foundName, first) * step < 0)
            copyName(first, foundName);

        if (compareNames(foundName, current) * step > 0)
            if (best[0] == 0 || compareNames(foundName, best) * step < 0)
                copyName(best, foundName);
    }

    if (first[0] == 0)
        return 0;
    copyName(current, best[0] ? best : first);
    return 1;
}

/* Remplace line[nameStart..cursor] par current[], touche par touche. */
static int typeName(void)
{
    int oldLength, newLength, same, i;

    oldLength = cursor - nameStart;
    newLength = 0;
    while (current[newLength])
        newLength++;
    if (lineLength - oldLength + newLength > LINE_MAX)
        return 0;

    same = 0;                   /* debut commun : inutile de le retaper */
    while (same < oldLength && same < newLength
           && line[nameStart + same] == current[same])
        same++;

    for (i = same; i < oldLength; i++)
        keys[keyCount++] = BACKSPACE;
    for (i = same; i < newLength; i++)
        keys[keyCount++] = current[i];

    expectedCursor = nameStart + newLength;
    return 1;
}

/* step = 1 pour TAB, -1 pour Maj+TAB */
void completeWord(int step)
{
    int done;

    keyCount = 0;
    done = 1;
    if (!cycling || cursor != expectedCursor)
        done = preparePattern();

    cycling = done && findNeighbour(step) && typeName();
    if (!cycling)
        beep();
}
