#include <stddef.h>
#include <stdio.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h> // TO USE ANSI Escape Sequences
#endif

#define LOW_HEALTH            2 

/* ANSI escape sequences. \x1b is the ESC character, "[...m" selects a colour. */
#define ANSI_RESET       "\x1b[0m"
#define COLOR_WALL       "\x1b[34m"      /* blue */
#define COLOR_FLOOR      "\x1b[90m"      /* bright black = dark grey */
#define COLOR_GEM        "\x1b[93m"      /* bright yellow */
#define COLOR_PLAYER     "\x1b[1;92m"    /* bold bright green */
#define COLOR_CHASER     "\x1b[91m"      /* bright red */
#define COLOR_WANDERER   "\x1b[95m"      /* bright magenta */
#define COLOR_PROTECTOR  "\x1b[96m"      /* bright cyan */
#define COLOR_GOOD       "\x1b[92m"      /* bright green */
#define COLOR_DANGER     "\x1b[91m"      /* bright red */
#define VIEW_RADIUS           5   /* How far the player can see, in cells. */
#define WALL_BLOCK       "\x1b[44m"      /* blue BACKGROUND: a space on it looks like a solid block */

#ifndef ENABLE_VIRTUAL_TERMINAL_PROCESSING
#define ENABLE_VIRTUAL_TERMINAL_PROCESSING 0x0004   /* older MinGW headers may lack it */
#endif

#define PERCENT_SCALE       100   /* rand() % 100 gives a 0-99 roll */
#define WALL_CHANCE_PCT      12   /* % of interior cells that become walls */
#define START_SAFE_DIST       5   /* keep x + y below this free of random walls */
#define TOTAL_GEMS            6   /* Total gems in the game. */
#define NUM_ENEMIES           3   
#define NUM_DIRECTIONS        4   /* UP, DOWN, RIGHT, LEFT. No Diagonal movement. */
#define MIN_CHASE_DISTANCE    4   /* Minimum distance the player should be from the Protector for the chase to start. */
#define ENEMY_COUNT           5   /* How many enemies to spawn. */
#define ENEMY_TYPE_COUNT      3
#define ENEMY_MIN_START_DIST 10
#define INPUT_LINE_SIZE      32
#define BENCH_RUNS         1000

#define WORLD_SEED           42

typedef struct Game Game;
typedef struct Entity Entity;

// Utilizing Function pointers
typedef void (*AIFn)(Game *, Entity *);

struct Entity 
{
    char symbol; 
    int16_t x, y; 
    AIFn ai_behavior;   /* pointer to function */
    Entity *next;       /* pointer to next node: singly linked list */
    
    /*
    Memory layout of Entity structure:
    
    [symbol][x][y][ai_behavior][next] 
    ^
    
    */
};


struct Game 
{
    int16_t width, height;  
    int16_t gems_remaining;
    int16_t health; 
    int16_t turn_count; 
    char *map;  /*  block of width*height chars, treated as a 2D grid */
    Entity *player;  
    Entity *enemies;        /* head of linked list */
    
    /*
    Memory Layout of Game structure:
    
    [width][height][gems_remaining][health][turn_count][map][player][enemies]
    ^
    
    */ 
   
};



/* PTR LESSON: 2D -> 1D with pointer arithmetic.
 * `map + y*width + x` is a char* pointing at cell (x,y). Adding an int to a
 * pointer moves by that many ELEMENTS (here 1 byte each), not bytes. */

 static char *cell_at(Game *game, int16_t x, int16_t y)
{
    return game->map + (ptrdiff_t)y * game->width + x;
}

static int16_t sign_of(int16_t value) 
{ 
    return (value > 0) - (value < 0); 
}

static Entity **find_enemy_link(Game *game, int16_t x, int16_t y)
{
    Entity **link = &game->enemies;

    while (*link && !((*link)->x == x && (*link)->y == y))
    {
        link = &(*link)->next;
    }
    
    return link;
}

/* Moving Entities and checking whether the movement is valid.*/
static bool try_move(Game *game, Entity *mover, int16_t delta_x, int16_t delta_y)
{
    int16_t new_x = delta_x + mover->x;
    int16_t new_y = delta_y + mover->y;

    if(*cell_at(game, new_x, new_y) == '#') return false;

    if (mover != game->player && *find_enemy_link(game, new_x, new_y) != NULL) return false; 

    if(mover != game->player && new_x == game->player->x && new_y == game->player->y)
    {
        --game->health;
        return false;
    }

    mover->x = new_x;
    mover->y = new_y;

    return true;
}

static void ai_chase(Game *game, Entity *self)
{
    int16_t delta_x = sign_of(game->player->x - self->x);
    int16_t delta_y = sign_of(game->player->y - self->y);

    bool needs_horizontal = delta_x != 0;
    bool needs_vertical   = delta_y != 0;

    if (needs_horizontal && try_move(game, self, delta_x, 0)) return;

    if (needs_vertical)
    {
        try_move(game, self, 0, delta_y);
    } 
}

static void ai_wander(Game *game, Entity *self)
{
    int16_t direction = rand() % NUM_DIRECTIONS;
    
    int16_t delta_x = (direction == 0) - (direction == 1);
    int16_t delta_y = (direction == 2) - (direction == 3);

    try_move(game, self, delta_x, delta_y);
}

static void ai_protect(Game *game, Entity *self)
{
    int16_t distance = abs(game->player->x - self->x) + abs(game->player->y - self->y);
    
    if(distance < MIN_CHASE_DISTANCE)
    {
        ai_chase(game, self);
    }
}



static void kill_enemy_at(Game *game, int16_t x, int16_t y)
{
    Entity **enemy_link = find_enemy_link(game, x, y);
    
    if (*enemy_link) 
    {
        Entity *dead_enemy = *enemy_link;
        *enemy_link = dead_enemy->next;
        
        free(dead_enemy);
    }
}

/* PTR LESSON: out-parameters. We can't return two ints, so the caller
 * passes the addresses of its variables and we write through them. */
static void find_random_empty_cell(Game *game, const char *reachable, int16_t min_x_plus_y, int16_t *out_x, int16_t *out_y)
{
    int16_t candidate_x, candidate_y;
    
    do 
    {
        candidate_x = 1 + rand() % (game->width - 2);
        candidate_y = 1 + rand() % (game->height - 2);

    } while (*cell_at(game, candidate_x, candidate_y) != '.'                        || 
             *(reachable + (ptrdiff_t)candidate_y * game->width + candidate_x) == 0 || 
              (candidate_x + candidate_y < min_x_plus_y)                            ||
             *find_enemy_link(game, candidate_x, candidate_y) != NULL);
    
    *out_x = candidate_x;
    *out_y = candidate_y;
}

/* PTR LESSON: pointer to the head pointer (Entity **).
 * We modify the caller's `list_head` variable itself, so we need its address. */
static Entity *spawn_entity(Entity **list_head, int16_t x, int16_t y, char symbol, AIFn ai_behavior)
{
    Entity *new_entity = malloc(sizeof *new_entity);
    
    if (!new_entity) exit(1);
    
    *new_entity = (Entity){ symbol, x, y , ai_behavior, NULL };
    new_entity->next = *list_head; 
    *list_head = new_entity;        
    
    return new_entity;
}

// World Generation
static void generate_world(Game *game)
{
    size_t cell_count = (size_t)game->height * game->width;
    
    for(char *cell_ptr = game->map, *map_end = game->map + cell_count; cell_ptr < map_end; cell_ptr++ )
    {
        // loop goes from cell 1 to cell height *  width

        ptrdiff_t offset = cell_ptr - game->map;   /* pointer - pointer = element count */
        int16_t x = offset % game->width;
        int16_t y = offset / game->width;

        bool is_border = x == 0 || y == 0 || x == game->width - 1 || y == game->height - 1;
        bool is_near_start = x + y < START_SAFE_DIST;

        /* Placing walls and floor appropriately.
        The rules are that if the cell is a border put a '#' and if it a florr*/
        *cell_ptr = (is_border || (!is_near_start && rand() % PERCENT_SCALE < WALL_CHANCE_PCT)) ? '#' : '.';
    }
        
    // 
    char *reachable = calloc((size_t)(cell_count), sizeof(char));
    
    if(!reachable) exit(EXIT_FAILURE);

    *(reachable + game->width + 1) = 1; // reachable[game->width + 1] = 1

    bool changed = true;
    do {
        changed = false;
        for (int16_t y = 1; y < game->height - 1; y++)  /* y = [1, game->height - 1) */
        {
            for (int16_t x = 1; x < game->width - 1; x++) /* x = [1, game->width - 1) */
            {
                int16_t cell_index = y * game->width + x;

                if (*(reachable + cell_index) || *(game->map + cell_index) == '#') continue;

                bool next_to_reachable = *(reachable + cell_index - 1) || 
                                         *(reachable + cell_index + 1) ||
                                         *(reachable + cell_index - game->width) || 
                                         *(reachable + cell_index + game->width);

                if (next_to_reachable) 
                {
                    *(reachable + cell_index) = 1;
                    changed = true;
                }
            }
        }
    } while (changed);

    game->gems_remaining = TOTAL_GEMS;
    for (int16_t gem_number = 0; gem_number < game->gems_remaining; gem_number++) 
    {
        int16_t gem_x;
        int16_t gem_y;
        
        find_random_empty_cell(game, reachable, 0, &gem_x, &gem_y);
        
        *cell_at(game, gem_x, gem_y) = '$';
    }

    free(reachable);

}

/* Turns on ANSI colour handling in the Windows console. Other systems need nothing. */
static void enable_ansi(void)
{
#ifdef _WIN32
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    if (out == INVALID_HANDLE_VALUE) return;

    DWORD mode = 0;
    if (!GetConsoleMode(out, &mode)) return;

    SetConsoleMode(out, mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#endif
}

static const char *color_for(char symbol)
{
    switch (symbol)
    {
        case '#': return COLOR_WALL;
        case '.': return COLOR_FLOOR;
        case '$': return COLOR_GEM;
        case '@': return COLOR_PLAYER;
        case 'C': return COLOR_CHASER;
        case 'W': return COLOR_WANDERER;
        case 'P': return COLOR_PROTECTOR;
        default:  return ANSI_RESET;
    }
}

/* True if cell (x, y) is inside a circle of VIEW_RADIUS around the player.
 * Squared distances are compared, so no square root is needed. */
static bool is_visible(Game *game, int x, int y)
{
    int dx = x - game->player->x;
    int dy = y - game->player->y;

    return dx * dx + dy * dy <= VIEW_RADIUS * VIEW_RADIUS;
}

static void render(Game *game)
{
    size_t cell_count = (size_t)game->width * game->height;
    char *frame_buffer = malloc(cell_count);
    
    if (!frame_buffer) exit(1);
    
    memcpy(frame_buffer, game->map, cell_count);

    for (Entity *enemy = game->enemies; enemy; enemy = enemy->next)
    {
        *(frame_buffer + (ptrdiff_t)enemy->y * game->width + enemy->x) = enemy->symbol;
    }

    // DRAW PLAYER (Add this block)
    if (game->player)
    {
        *(frame_buffer + (ptrdiff_t)game->player->y * game->width + game->player->x) = game->player->symbol;
    }
    
    const char *health_color = (game->health <= LOW_HEALTH) ? COLOR_DANGER : COLOR_GOOD;

    printf("\nHP:%s%d" ANSI_RESET "  Gems left:" COLOR_GEM "%d" ANSI_RESET "  Turn:%d\n", health_color, game->health, game->gems_remaining, game->turn_count);
    

    for (const char *row_start = frame_buffer, *buffer_end = frame_buffer + cell_count; row_start < buffer_end; row_start += game->width) 
    {
         for (const char *cell = row_start, *row_end = row_start + game->width; cell < row_end; cell++)
        {
                        ptrdiff_t offset = cell - frame_buffer;
            int x = (int)(offset % game->width);
            int y = (int)(offset / game->width);

            if (!is_visible(game, x, y))
            {
                putchar(' ');                                  /* fog */
            }
            else if (*cell == '#')
            {
                fputs(WALL_BLOCK " " ANSI_RESET, stdout);      /* solid wall */
            }
            else
            {
                fputs(color_for(*cell), stdout);
                putchar(*cell);
            }
        }

        fputs(ANSI_RESET "\n", stdout);
    }

    free(frame_buffer);
}

/* Prints real addresses so you can SEE the math. */
static void print_xray(Game *game)
{
    char *cell_under_player = cell_at(game, game->player->x, game->player->y);

    printf("\n---------> POINTER X-RAY <---------\n");

    printf("map base            : %p\n", (void *)game->map);
    printf("cell under player   : %p  (= base + %td)\n", (void *)cell_under_player, cell_under_player - game->map);
    printf("y*width + x         : %d*%d + %d = %d\n", game->player->y, game->width, game->player->x, game->player->y * game->width + game->player->x);
    printf("sizeof(Entity)      : %zu bytes, player at %p\n", sizeof(Entity), (void *)game->player);
    printf("ai_chase code addr  : %p\n", (void *)ai_chase);
    printf("enemy list (head -> next -> ... -> NULL):\n");

    for (Entity *enemy = game->enemies; enemy; enemy = enemy->next)
    {
        printf("  [%p] '%c' at (%d,%d) ai=%p next=%p\n",(void *)enemy, enemy->symbol, enemy->x, enemy->y, (void *)enemy->ai_behavior, (void *)enemy->next);
    }
    
    printf("---------------------\n");
            
}

static void free_all(Game *game)
{
    Entity *enemy = game->enemies;

    while (enemy) 
    {
        Entity *next_enemy = enemy->next;
        free(enemy);
        enemy = next_enemy;
    }

    free(game->player);
    free(game->map);
}

int main(void)
{
    enable_ansi();
    srand(WORLD_SEED);
    
    Game game_state = { 0 };
    Game *game = &game_state;
    game->width = 30;
    game->height = 12;
    game->health = 5;

    game->map = malloc((size_t)game->width * game->height);
    
    if (!game->map) return 1;

    generate_world(game);

    Entity *standalone_list_head = NULL;

    game->player = spawn_entity(&standalone_list_head, 1, 1, '@', NULL);

    /* PTR LESSON: a "table of function pointers" walked with pointer math.
     * We use a heap block instead of a [] array to keep our no-[] promise. */

    AIFn *ai_table = malloc(NUM_ENEMIES * sizeof *ai_table);
    char *symbol_table = malloc(NUM_ENEMIES * sizeof(char));

    /* Filling up the AI behavior and Symbol Arrays.*/
    *(ai_table + 0) = ai_chase; *(symbol_table + 0) = 'C';
    *(ai_table + 1) = ai_wander; *(symbol_table + 1) = 'W';
    *(ai_table + 2) = ai_protect; *(symbol_table + 2) = 'P';

    char *all_cells_ok = malloc((size_t)game->width * game->height);
    if(!all_cells_ok) return 1;

    memset(all_cells_ok, 1, (size_t)game->width * game->height);

    for (int enemy_number = 0; enemy_number < ENEMY_COUNT; enemy_number++) 
    {
        int16_t spawn_x, spawn_y;
        find_random_empty_cell(game, all_cells_ok, ENEMY_MIN_START_DIST, &spawn_x, &spawn_y);
        spawn_entity(&game->enemies, spawn_x, spawn_y,*(symbol_table + enemy_number % ENEMY_TYPE_COUNT), *(ai_table + enemy_number % 3));
    }

    free(all_cells_ok);
    free(symbol_table);
    free(ai_table);

    char *input_line = malloc(INPUT_LINE_SIZE);

    if (!input_line) return 1;
    render(game);

    bool playing = true;

    while (playing && game->health > 0 && game->gems_remaining > 0) 
    {
        printf("move (wasd) / p / q > ");
        fflush(stdout);
        
        if (!fgets(input_line, INPUT_LINE_SIZE, stdin)) break;

        int16_t delta_x = 0, delta_y = 0;
        switch (*input_line) 
        {
            case 'w': delta_y = -1; break;
            case 's': delta_y = 1; break;
            case 'a': delta_x = -1; break;
            case 'd': delta_x = 1; break;
            case 'p': print_xray(game); continue;
            case 'q': playing = false; continue;
            default: continue;
        }

        int16_t target_x = game->player->x + delta_x;
        int16_t target_y = game->player->y + delta_y;

        Entity **enemy_at_target = find_enemy_link(game, target_x, target_y);

        if (*enemy_at_target) 
        {
            kill_enemy_at(game, target_x, target_y);
        } 
        else if (try_move(game, game->player, delta_x, delta_y)) 
        {
            char *target_cell = cell_at(game, game->player->x, game->player->y);
            if (*target_cell == '$') 
            {
                *target_cell = '.';
                game->gems_remaining--;
            }
        }

        /* Every enemy thinks by calling through its stored function pointer. */
        for (Entity *enemy = game->enemies; enemy; enemy = enemy->next)
        {
            enemy->ai_behavior(game, enemy);

        }

        game->turn_count++;
        render(game);
    }


    if (game->gems_remaining == 0) 
    {
        printf(COLOR_GOOD "\nYou collected every gem. You win!\n" ANSI_RESET);
    } 
    else if (game->health <= 0) 
    {
        printf("\nYou died. Rerun and try again.\n");
    } 
    else 
    {
        printf("\nBye.\n");
    }

    free(input_line);
    free_all(game);
    return 0;
    
}