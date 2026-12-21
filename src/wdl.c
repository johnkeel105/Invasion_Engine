/* wdl.c — .wdl scenery placement parser.
 * Retail: dispatcher 0x0042ca00 over table 0x004d0670
 * (create/label/operate/inert/setcolor).  position/forward are not
 * in the table: the create handler (0x0042e4f0) consumes them, so
 * they become children of the create command here.  label/operate/
 * inert/setcolor dispatch at top level and apply to the placement
 * most recently created (inference from data order).
 * Module name is ours; only d3dmain.c is evidenced as original.
 */
#include "asc.h"

#include <string.h>

static int create_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry);
static const AscDispatch wdl_sub_table[] = {
    { "position", 0, "V", NULL },
    { "forward",  0, "G", NULL },
    { NULL, 0, NULL, NULL }
};

const AscDispatch asc_wdl_table[] = {
    { "create",   0x0042e4f0, "S",        create_handler },
    { "label",    0x0042e6d0, "S",        NULL },
    { "operate",  0x0042e770, "S [N N N]", NULL },
    { "inert",    0x0042e710, "",         NULL },
    { "setcolor", 0x0042e730, "N N N",    NULL },
    { NULL, 0, NULL, NULL }
};

static int create_handler(AscParser *p, AscCommand *cmd,
                          const AscDispatch *entry)
{
    int rc;
    if (!asc_consume_spec(p, cmd, entry->spec))
        return 0;
    while ((rc = asc_parse_one(p, wdl_sub_table, cmd)) > 0)
        ;
    return rc == 0;
}

int asc_parse_wdl(AscReader *r, AscResult *res)
{
    AscParser p;
    memset(&p, 0, sizeof p);
    p.r = r;
    p.res = res;
    p.depth = 0;
    return asc_parse_list(&p, asc_wdl_table, NULL, NULL, NULL, 0);
}
