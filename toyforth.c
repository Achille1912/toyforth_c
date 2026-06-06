 #include <stdio.h>
 #include <stdlib.h>
 #include <ctype.h>
 #include <string.h>
 #include <assert.h>


#define TF_OK 0
#define TF_ERR 1

#define TFOBJ_TYPE_INT 0
#define TFOBJ_TYPE_STR 1
#define TFOBJ_TYPE_BOOL 2
#define TFOBJ_TYPE_LIST 3
#define TFOBJ_TYPE_SYMBOL 4
#define TFOBJ_TYPE_ALL 255 // used by listPopType and other functions
typedef struct tfobj{
    int type; // TFOBJ_TYPE_*
    int refcount;
    union{
        /* INT - BOOL TYPE */
        int i;
        /* STRING - SYMBOL TYPE */
        struct {
            char *ptr;
            size_t len;
        }str;
        /* LIST TYPE */
        struct {
            struct tfobj **ele;
            size_t len;
        }list;
    };

} tfobj;



/* FUNCTION TABLE ENTRY. */
struct tfctx;
typedef struct FunctionTableEntry{
    tfobj *name;
    int (*callback) (struct tfctx *ctx, char *name);
    tfobj *user_list;
} tfprocentry;


struct FunctionTable{
    tfprocentry **func;
    size_t func_count;
};

typedef struct tfctx{
    tfobj *stack;
    struct FunctionTable functable;
} tfctx;



typedef struct tfparser{
    char *prg;  // The program to compile into a list. 
    char *p;    // Next token to parse.

} tfparser;

/* ================ Function Prototypes ================*/
void retain(tfobj *o);
void release(tfobj *o);

int ctxCheckStackMinLen(tfctx *ctx, size_t min);
tfobj *ctxStackPop(tfctx *ctx, int type);
void ctxStackPush(tfctx *ctx, tfobj *obj);
void registerCFunction(tfctx *ctx, char *name,
    int(*callback)(tfctx *ctx, char *name));

/* ================ Allocations Wrappers ================*/

/* This function wrap the 'malloc' function in order to implement the OOM check.*/
void *xmalloc(size_t size){
    void *ptr = malloc(size);
    if(!ptr){
        fprintf(stderr, "OUT OF MEMORY.");
        exit(1);
    }
    return ptr;
}

/* xrealloc the list, from len to len+1 elements (tfobj pointers)*/
/*
    +--------+      +---------+
    |LLLLLLLL|   -> |LLLLLLLLL|   <=>  xrealloc(initial_ptr, size of the new space)
    +--------+      +---------+
        len             len+1
*/
void *xrealloc(void *old_ptr, size_t size){
    void *ptr = realloc(old_ptr, size);
    if(!ptr){
        fprintf(stderr, "OUT OF MEMORY.");
        exit(1);
    }
    return ptr;
}


/* ================ Object Related Functions ================*/

/* Allocate and initialize a new Toy Forth object.*/
tfobj *createObject(int type){
    tfobj *o = xmalloc(sizeof(tfobj));
    o->type = type;
    o->refcount = 1;
    return o;
}

tfobj *createStringObject(char *s, size_t len){
    tfobj *o = createObject(TFOBJ_TYPE_STR);
    o->str.ptr= s;
    o->str.len = len;
    return o;  
}

tfobj *createSymbolObject(char *s, size_t len){
    tfobj *o = createObject(TFOBJ_TYPE_SYMBOL);
    o->str.ptr= s;
    o->str.len = len;
    return o; 
}

int compareStringObject(tfobj *a, tfobj *b){
    size_t minlen = a->str.len < b->str.len ? a->str.len : b->str.len;
    int cmp = memcmp(a->str.ptr, b->str.ptr, minlen);
    
    if(cmp == 0){
        if (a->str.len == b->str.len) return 0;
        else if (a->str.len > b->str.len) return 1;
        else return -1;
    }else{
        if(cmp < 0) return -1;
        else return 1;
    }
}

tfobj *createIntObject(int i){
    tfobj *o = createObject(TFOBJ_TYPE_INT);
    o->i = i;
    return o;
}

tfobj *createBoolObject(int i){
    tfobj *o = createObject(TFOBJ_TYPE_BOOL);
    o->i = i;
    return o;
}

/* */
void freeObj(tfobj *o){
    switch(o->type){
        case TFOBJ_TYPE_LIST:
            for(size_t i =0; i < o->list.len; i++){
                tfobj *ele = o->list.ele[i];
                release(ele);
            }
            break;
        case TFOBJ_TYPE_SYMBOL:
        case TFOBJ_TYPE_STR:
            free(o->str.ptr);
            break;
    }
    free(o);

}

void retain(tfobj *o){
    o->refcount++;
}

void release(tfobj *o){
    assert(o->refcount>0);
    o->refcount--;
    if (o->refcount == 0) freeObj(o);
}

/* ========================== List Object ==========================*/
tfobj *createListObject(void){
    tfobj *o = createObject(TFOBJ_TYPE_LIST);
    o->list.ele = NULL;
    o->list.len = 0;
    return o;
}

/*Add the new element at the end of the list */
void listPush(tfobj *l, tfobj *ele){
    l->list.ele = xrealloc(l->list.ele,sizeof(tfobj*) * (l->list.len+1));
    l->list.ele[l->list.len] = ele;
    l->list.len++;
}


tfobj *listPopType(tfctx *ctx, int type){
    if(ctx->stack->list.len == 0) return NULL;
    tfobj *to_pop = ctx->stack->list.ele[ctx->stack->list.len-1];
    if(ctx->stack->list.ele[ctx->stack->list.len-1]->type != type) return NULL;
    if (type != TFOBJ_TYPE_ALL && to_pop->type !=type) return NULL;

    ctx->stack->list.len--;
    if(ctx->stack->list.len == 0){
        free(ctx->stack->list.ele);
        ctx->stack->list.ele = NULL;
    }else{
        ctx->stack->list.ele = xrealloc(ctx->stack->list.ele, sizeof(tfobj*)*(ctx->stack->list.len));
    }
    return to_pop;
}

tfobj *listPop(tfctx *ctx){
    return listPopType(ctx, TFOBJ_TYPE_ALL);
}
/* ============= Turn program into toy forth list ============= */
void parseSpaces(tfparser *parser){
    while(isspace(parser->p[0])) parser->p++;
}

#define MAX_NUM_LEN 128
tfobj *parseNumber(tfparser *parser){
    char buf[MAX_NUM_LEN];
    char *start =  parser->p;
    char *end;

    if (parser->p[0] == '-') parser->p++;
    while(parser->p[0] && isdigit(parser->p[0])) parser->p++;
    end = parser->p;
    int numlen = end-start;
    if (numlen>=MAX_NUM_LEN) return NULL;

    memcpy(buf, start, numlen);
    buf[numlen] = 0;

    tfobj *o = createIntObject(atoi(buf));
    return o;
}

/* Return true if the character 'c' is one of the characters
    acceptable for our symbols.
*/
int is_symbol_char(int c){
    char symchar[] = "+-*/%";
    return isalpha(c) || strchr(symchar,c) != NULL;
}

tfobj *parseSymbol(tfparser *parser){
    char *start = parser->p;
    while(parser->p[0] && is_symbol_char(parser->p[0])) parser->p++;

    int numlen = parser->p - start;
    char *buf = xmalloc(numlen+1);
    memcpy(buf, start, numlen);
    buf[numlen] = '\0';

    return createSymbolObject(buf, numlen);
}


/*
    This function converts the tfparser object into a TFOBJ_TYPE_LIST
    made of TFOBJ_TYPE_*
*/
tfobj *compile(char *prg){
    tfobj *o;
    tfparser parser;
    
    parser.prg = prg;
    parser.p = prg;
    char *token_start = parser.p;
    tfobj *parsed = createListObject();
    
    while(parser.p[0] != '\0'){
        parseSpaces(&parser);
        if(parser.p[0] == 0) break; // End of program reached.
        if (isdigit(parser.p[0]) || (parser.p[0] == '-' 
            && isdigit(parser.p[1])))            // DIGIT
            o = parseNumber(&parser);
        else if (is_symbol_char(parser.p[0]))    // SYMBOL
            o = parseSymbol(&parser);
        else{
            o = NULL;
            printf("Syntaxt error near: %32s ...\n", token_start);
            return NULL;
        }

        if (o == NULL){
            release(parsed);
            printf("Syntaxt error near: %32s ...\n", token_start);
            return NULL;
        }else{
            listPush(parsed,o);
        }
    }
    return parsed;
}

/* ================ Basic standard library ================*/
int basicMathFunctions(tfctx *ctx, char *name){
    if (ctxCheckStackMinLen(ctx, 2)) return TF_ERR;
    tfobj *b = ctxStackPop(ctx,TFOBJ_TYPE_INT);
    if ( b == NULL) return TF_ERR;
    tfobj *a = ctxStackPop(ctx,TFOBJ_TYPE_INT);
    if (a == NULL){
        ctxStackPush(ctx, a);
        return TF_ERR;
    }
    int result = 0;
    switch (name[0]){
        case '+' : result = a->i + b->i; break;
        case '-' : result = a->i - b->i; break;
        case '*' : result = a->i * b->i; break;
    }
    release(a);
    release(b);
  
    ctxStackPush(ctx, createIntObject(result));
    return TF_OK;
}


/* ================ Execution and context ================*/
tfctx *createContext(void){
    tfctx *ctx = xmalloc(sizeof(tfctx));
    ctx->stack = createListObject();
    ctx->functable.func = NULL;
    ctx->functable.func_count = 0;

    registerCFunction(ctx, "+", basicMathFunctions);
    return ctx;
}

tfprocentry *getFunctionByName(tfctx *ctx, tfobj *name){
    for (size_t i = 0; i < ctx->functable.func_count; i++){
        tfprocentry *fe = ctx->functable.func[i];
        if (compareStringObject(fe->name, name)==0)
            return fe;
    }
    return NULL;
}

int ctxCheckStackMinLen(tfctx *ctx, size_t min){
    return (ctx->stack->list.len < min)? TF_ERR:TF_OK;
}

tfobj *ctxStackPop(tfctx *ctx, int type){
    return listPopType(ctx, type);
}

void ctxStackPush(tfctx *ctx, tfobj *obj){
    listPush(ctx->stack, obj);
}









/* Push a new function entry in the context. It's up to the caller
to set either the C callback or the list representing the user
defined function.*/
tfprocentry *registerFunction(tfctx *ctx, tfobj *name){
    ctx->functable.func = xrealloc(ctx->functable.func, sizeof(tfprocentry*) * (ctx->functable.func_count + 1));
    tfprocentry *fe = xmalloc(sizeof(tfprocentry));
    ctx->functable.func[ctx->functable.func_count] = fe;
    ctx->functable.func_count++;
    fe->name = name;
    retain(name);
    fe->callback= NULL;
    fe->user_list=NULL;
    return fe;
}


/* Register a new function with the given name in the function table
of the context. The function can't fail since if a function with the 
same name already exist, it gets replaced by the new one.*/
void registerCFunction(tfctx *ctx, char *name, int(*callback) (tfctx *ctx, char *name)){
    tfprocentry *fe;
    tfobj *oname = createStringObject(name, strlen(name));
    fe = getFunctionByName(ctx, oname);
    if(fe){
        if (fe->user_list) {
            release(fe->user_list);
            fe->user_list = NULL;
        }
        fe->callback=callback;
    }else{
        fe = registerFunction(ctx, oname);
        fe->callback = callback;
    }
    release(oname);
}




/* Try to resolve and call the function associated with the symbol name 'word'. 
    return 0 if the symbol was actually bound to some function and was executed, return 1 otherwise.
*/
int callSymbol(tfctx *ctx, tfobj *word){
    tfprocentry *proc_entry = getFunctionByName(ctx,word);
    if(proc_entry==NULL) return TF_ERR;
    if(proc_entry->user_list){
        // TODO
        return TF_ERR;
    }else{
        return proc_entry->callback(ctx, proc_entry->name->str.ptr);
    }

}

/* Execute the Toy Forth program stored into the list 'prg'. */
int exec(tfctx *ctx, tfobj *prg){
    assert(prg->type == TFOBJ_TYPE_LIST);
    for(size_t i = 0; i < prg->list.len; i++){
        tfobj *word = prg->list.ele[i];
        switch(word->type){
            case TFOBJ_TYPE_SYMBOL:
                if(callSymbol(ctx, word) == TF_ERR) {
                    printf("ERROR\n");
                    return TF_ERR;
                }
                break;
            default:
                ctxStackPush(ctx, word);
                retain(word);
                break;
        }
    }
    return TF_OK;
}






void print_object(tfobj *o){
    switch(o->type){
        case TFOBJ_TYPE_INT:
            printf("%d", o->i);
            break;
        case TFOBJ_TYPE_LIST:
            printf("[");
            for(size_t i =0; i < o->list.len; i++){
                tfobj *ele = o->list.ele[i];
                print_object(ele);
                if(i<o->list.len-1)
                    printf(" ");
            }
            printf("]");
            break;
        case TFOBJ_TYPE_STR:
            printf("\"%s\"", o->str.ptr);
                break;
        case TFOBJ_TYPE_SYMBOL:
            printf("%s", o->str.ptr);
            break;
        default:
            printf("?");
            break;
    }
}



/* ================ Main ================*/

int main (int argc, char **argv ){
   if (argc != 2) {
    fprintf(stderr, "Usage: %s file\n", argv[0]);
    return 1;
    }

    
    FILE *fp = fopen(argv[1],"r");
    if (fp == NULL){
        perror("Opening Toy Forth program.");
        return 1;
    }
    fseek(fp, 0, SEEK_END);
    long file_size = ftell(fp);
    printf("Source file size: %ld\n", file_size);
    char *prgtext = xmalloc(file_size+1);
    fseek(fp, 0, SEEK_SET);
    size_t l = fread(prgtext, 1, file_size, fp);
    printf("Letto: %ld\n", l);
    prgtext[file_size]=0;
    fclose(fp);
    
    printf("Program text: %s\n", prgtext);
    tfobj *prg = compile(prgtext);
    print_object(prg);
    printf("\n");
    tfctx *ctx = createContext();
    exec(ctx, prg);
    printf("Stack content at end: ");
    print_object(ctx->stack);
    printf("\n");
    return 0;
}
