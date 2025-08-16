#include "csapp.h"
#include "maze.h"
#include "debug.h"


/* Globals */
static pthread_mutex_t maze_mutex;
static int rows = 0;
static int cols = 0;
static OBJECT **global_maze = NULL;
static int dir_offset[NUM_DIRECTIONS][2] = 
{
  {-1, 0}, //North
  {0, -1}, //West
  {1, 0},  //South
  {0, 1}   //East
};

/* Wrapper/Error functions for convenience */
void error_msg(char *msg)
{
  fprintf(stderr, "Error: %s, %s\n", msg, strerror(errno));
  exit(EXIT_FAILURE);
}

static void Pthread_mutex_lock(pthread_mutex_t *mutex)
{
  int rc;
  if ((rc = pthread_mutex_lock(mutex)) != 0)
    debug("Pthread_mutex_lock error");
}

static void Pthread_mutex_unlock(pthread_mutex_t *mutex)
{
  int rc;
  if ((rc = pthread_mutex_unlock(mutex)) != 0)
    debug("error in unlock");
}

/* Direction and coordinate functions */

/* 1 if player is in bounds of the maze, 0 otw */
static inline int within_bounds(int r, int c)
{
  return (r >= 0 && r < rows && c >= 0 && c < cols);
}

/* Implementation */

void maze_init(char **template)
{
  if(pthread_mutex_init(&maze_mutex, NULL))
  {
    perror("Maze mutex initialization failed");
    exit(EXIT_FAILURE);
  }

  if(template == NULL || template[0] == NULL)
  {
    
    debug("Invalid maze");
    return;
  }

  Pthread_mutex_lock(&maze_mutex);

  cols = strlen(template[0]);
  while (template[rows] != NULL)
  {
    if(strlen(template[rows]) != cols)
      error_msg("Inconsistent dimensions :(");
    rows++;
  }

  global_maze = Malloc(sizeof(OBJECT *) * rows);
  for(int i = 0; i < rows; i++)
  {
    global_maze[i] = Malloc(sizeof(OBJECT) * cols);
    memcpy(global_maze[i], template[i], cols);
  }

  srand(time(NULL));

  debug("Maze initialized");
  Pthread_mutex_unlock(&maze_mutex);
}


void maze_fini()
{
  Pthread_mutex_lock(&maze_mutex);
  if(global_maze != NULL)
  {
    for(int i = 0; i < rows; i++)
      Free(global_maze[i]);

    Free(global_maze);
    global_maze = NULL;
    rows = 0;
    cols = 0;
  }
  
  Pthread_mutex_unlock(&maze_mutex);
  pthread_mutex_destroy(&maze_mutex);
  debug("Maze finalized");
}

int maze_get_rows()
{
  Pthread_mutex_lock(&maze_mutex);
  int response = rows;
  Pthread_mutex_unlock(&maze_mutex);
  return response;
}

int maze_get_cols()
{
  Pthread_mutex_lock(&maze_mutex);
  int response = cols;
  Pthread_mutex_unlock(&maze_mutex);
  return response;
}

int maze_set_player(OBJECT avatar, int row, int col)
{
  Pthread_mutex_lock(&maze_mutex);
  int status = -1;
  
  if(!IS_AVATAR(avatar))
  {
    debug("Not a valid avatar: %c", avatar);
  } 
  else if(!within_bounds(row, col))
  {
    debug("Not in bounds: (%d, %d)", row, col);
  }
  else if(!IS_EMPTY(global_maze[row][col]))
  {
    debug("coordinates (%d, %d) not empty, has %c", row, col, global_maze[row][col]);
  }
  else
  {
    global_maze[row][col] = avatar;
    debug("placed character at (%d, %d)", row, col);
    status = 0;
  }
  Pthread_mutex_unlock(&maze_mutex);
  return status;
}

int maze_set_player_random(OBJECT avatar, int *rowp, int *colp)
{
  Pthread_mutex_lock(&maze_mutex);
  int status = -1;
  unsigned long attempts = 0;
  unsigned long max_attempts = rows * cols * 10;

  if(!IS_AVATAR(avatar))
  {
    debug("Not a valid avatar: %c", avatar);
    Pthread_mutex_unlock(&maze_mutex);
    return -1;
  }
  if(rows <= 0 || cols <= 0)
  {
    debug("Maze not initialized: %c", avatar);
    Pthread_mutex_unlock(&maze_mutex);
    return -1;
  }

  while(max_attempts > attempts++)
  {
    int r = rand() % rows;
    int c = rand() % cols;
    if(IS_EMPTY(global_maze[r][c])) {
      *rowp = r;
      *colp = c;
      global_maze[r][c] = avatar;
      debug("Placed avatar %c randomly at (%d, %d)", avatar, r, c);
      status = 0;
      break;
    }
  }
  Pthread_mutex_unlock(&maze_mutex);
  return status;
}

void maze_remove_player(OBJECT avatar, int row, int col)
{
  Pthread_mutex_lock(&maze_mutex);
  if(!within_bounds(row, col))
  {
    debug("Player out of bounds");
  }
  else if(global_maze[row][col] != avatar)
  {
    debug("Avatar not found at (%d, %d)", row, col);
  }
  else
  {
    global_maze[row][col] = EMPTY;
    debug("Removed avatar %c from (%d, %d)", avatar, row, col);
  }
  Pthread_mutex_unlock(&maze_mutex);
}

int maze_move(int row, int col, int dir)
{
  Pthread_mutex_lock(&maze_mutex);
  int status = -1;
  if(!within_bounds(row, col))
  {
    debug("Somehow out of bounds: (%d, %d)", row, col);
  }
  else if(!IS_AVATAR(global_maze[row][col]))
  {
    debug("Not avatar: %c", global_maze[row][col]);
  }
  else if(dir < NORTH || dir > EAST)
  {
    debug("dir is not one of the four compass directions");
  }
  else
  {
    int dir_row = dir_offset[dir][0];
    int dir_col = dir_offset[dir][1];

    int new_row = dir_row + row;
    int new_col = dir_col + col;

    if(!within_bounds(new_row, new_col) || !IS_EMPTY(global_maze[new_row][new_col]))
    {
      debug("can't run into wall! lol");
    }
    else
    {
      OBJECT avatar = global_maze[row][col];
      global_maze[new_row][new_col] = avatar;
      global_maze[row][col] = EMPTY;
      status = 0;
    }
  }
  Pthread_mutex_unlock(&maze_mutex);
  return status;
}

OBJECT maze_find_target(int row, int col, DIRECTION dir)
{
  Pthread_mutex_lock(&maze_mutex);
  OBJECT target = EMPTY;
  if(dir < NORTH || dir > EAST)
  {
    debug("Invalid direction");
    Pthread_mutex_unlock(&maze_mutex);
    return target;
  }

  int dir_row = dir_offset[dir][0];
  int dir_col = dir_offset[dir][1];

  int current_r = dir_row + row;
  int current_c = dir_col + col;


  while(within_bounds(current_r, current_c))
  {
    OBJECT obj = global_maze[current_r][current_c];
    if(IS_AVATAR(obj))
    {
      debug("found target");
      target = obj;
      break;
    }
    else if(IS_WALL(obj))
    {
      debug("can't find target");
      break;
    }
    
    current_r = current_r + dir_row;
    current_c = current_c + dir_col;  
  }

  Pthread_mutex_unlock(&maze_mutex);
  return target;
}

int maze_get_view(VIEW *view, int row, int col, DIRECTION gaze, int depth)
{
  if(depth <= 0) depth = 1;
  else if (depth > VIEW_DEPTH)
    depth = VIEW_DEPTH;

  Pthread_mutex_lock(&maze_mutex);
  int max_depth = depth;
  memset(view, EMPTY, sizeof(char) * VIEW_DEPTH * VIEW_WIDTH);
  int depth_filled = 0;

  int gaze_row = dir_offset[gaze][0];
  int gaze_col = dir_offset[gaze][1];

  DIRECTION left = TURN_LEFT(gaze);
  int left_row = dir_offset[left][0];
  int left_col = dir_offset[left][1];

  DIRECTION right = TURN_RIGHT(gaze);
  int right_row = dir_offset[right][0];
  int right_col = dir_offset[right][1];

  for(int d = 0; d < max_depth; d++)
  {
    //Corridor cell loc
    int corr_row = row + gaze_row * d;
    int corr_col = col + gaze_col * d;

    if(!within_bounds(corr_row, corr_col))
    {
      break;
    }

    //Left wall cell loc
    int left_wall_row = corr_row + left_row;
    int left_wall_col = corr_col + left_col;

    //Right wall cell loc
    int right_wall_row = corr_row + right_row;
    int right_wall_col = corr_col + right_col;

    if(within_bounds(left_wall_row, left_wall_col))
    {
      OBJECT obj = global_maze[left_wall_row][left_wall_col];
      (*view)[d][LEFT_WALL] = (!IS_EMPTY(obj) && !IS_AVATAR(obj)) ? obj : EMPTY;
    }

    if(within_bounds(right_wall_row, right_wall_col))
    {
      OBJECT obj = global_maze[right_wall_row][right_wall_col];
      (*view)[d][RIGHT_WALL] = (!IS_EMPTY(obj) && !IS_AVATAR(obj)) ? obj : EMPTY;
    }

    OBJECT obj = global_maze[corr_row][corr_col];
    (*view)[d][CORRIDOR] = obj;
    depth_filled = d + 1;

    if(IS_WALL(obj)) break;
  }

  Pthread_mutex_unlock(&maze_mutex);
  return depth_filled;
}

void show_view(VIEW *view, int depth)
{
  debug("View display (depth: %d):", depth);
  for (int d = 0; d < depth; d++)
  {
    debug("  [%d] %c | %c | %c", d, 
          (*view)[d][LEFT_WALL], 
          (*view)[d][CORRIDOR], 
          (*view)[d][RIGHT_WALL]);
  }
}

void show_maze()
{
  Pthread_mutex_lock(&maze_mutex);
  
  debug("Current maze (%d x %d):", rows, cols);
  
  // Print maze contents with left/right borders
  for (int r = 0; r < rows; r++)
  {
    for (int c = 0; c < cols; c++)
    {
      fputc(global_maze[r][c], stderr);
    }
    fputc('\n', stderr);
  }
  
  Pthread_mutex_unlock(&maze_mutex);
}