#define _GNU_SOURCE
#include "player.h"
#include "csapp.h"
#include "debug.h"
#include "maze.h"

#define MAX_PLAYERS 26
#define MAX_NAME_LEN 64
#define PURGATORY 3

typedef struct player {
  OBJECT avatar;
  char name[MAX_NAME_LEN + 1];
  int score;
  int clientfd;
  pthread_t tid;
  pthread_mutex_t mutex;
  int ref_count;

  int curr_row;
  int curr_col;
  DIRECTION curr_gaze;
  int in_maze;
  
  VIEW *prev_view;
  int view_invalid;
  int last_view_depth;

  volatile sig_atomic_t got_hit;
} PLAYER;

/* Global variables */
static PLAYER *player_map[MAX_PLAYERS];
static pthread_mutex_t map_mutex;
static int dir_offset[NUM_DIRECTIONS][2] = 
{
  {-1, 0}, //North
  {0, -1}, //West
  {1, 0},  //South
  {0, 1}   //East
};

/* Helpers */
static int get_player_index(OBJECT avatar) {
  if (avatar >= 'A' && avatar <= 'Z') {
      return avatar - 'A';
  }
  return -1;
}
static void broadcast_scores(PLAYER *scoring_player)
{
  if(!scoring_player) return;

  pthread_mutex_lock(&map_mutex);

  MZW_PACKET outgoing_score_pkt = {
    .type = MZW_SCORE_PKT,
    .param1 = scoring_player->avatar,
    .param2 = scoring_player->score
  };

  /* Send player new score to everyone else */
  for(int i = 0; i < MAX_PLAYERS; i++)
  {
    if(player_map[i] != NULL && player_map[i] != scoring_player)
    {
      PLAYER *recipient = player_ref(player_map[i], "broadcast to others");
      pthread_mutex_unlock(&map_mutex);

      player_send_packet(recipient, &outgoing_score_pkt, NULL);

      pthread_mutex_lock(&map_mutex);
      player_unref(recipient, "broadcast to others done");
    }
  }
  pthread_mutex_unlock(&map_mutex);

  /* Send all current scores to this player */
  MZW_PACKET individual_score_pkt = { .type = MZW_SCORE_PKT };
  pthread_mutex_lock(&map_mutex);

  for(int i = 0; i < MAX_PLAYERS; i++)
  {
    if(player_map[i] != NULL)
    {
      pthread_mutex_lock(&player_map[i]->mutex);
      individual_score_pkt.param1 = player_map[i]->avatar;
      individual_score_pkt.param2 = player_map[i]->score;

      pthread_mutex_unlock(&player_map[i]->mutex);
      player_send_packet(scoring_player, &individual_score_pkt, NULL);
    }
  }
  pthread_mutex_unlock(&map_mutex);
  
}

static void sigusr1_handler(int sig)
{
  debug("Thread %lu received SIGUSR1", pthread_self());
}

void player_init(void)
{
  if(pthread_mutex_init(&map_mutex, NULL) != 0)
  {
    debug("map mutex failed :()");
    exit(EXIT_FAILURE);
  }
  for(int i = 0; i < MAX_PLAYERS; i++)
  {
    player_map[i] = NULL;
  }
  Signal(SIGUSR1, sigusr1_handler);
  debug("initialized player_init");
}

void player_fini(void)
{
  pthread_mutex_lock(&map_mutex);
  for(int i = 0; i < MAX_PLAYERS; i++)
  {
    if(player_map[i] != NULL)
    {
      debug("Player %s is still in map (fd: %d, ref_count: %d)", 
        player_map[i]->name, 
        player_map[i]->clientfd, 
        player_map[i]->ref_count
      );
    }
  }
  pthread_mutex_unlock(&map_mutex);
  if(pthread_mutex_destroy(&map_mutex) != 0)
  {
    debug("map mutex destroy failed");
  }
  debug("player module finalized");
}

PLAYER *player_login(int clientfd, OBJECT avatar, char *name)
{
  if(name == NULL) name = "Anonymous";

  int index = get_player_index(avatar);
  if (index < 0) 
  {
    debug("Invalid avatar '%c'", avatar);
    return NULL;
  }

  pthread_mutex_lock(&map_mutex);

  PLAYER *new_player = NULL;
  if (player_map[index] != NULL) 
  { 
    debug("Avatar '%c' already in use.", avatar);
    int found_alt = 0;

    for (int i = 0; i < MAX_PLAYERS; i++) 
    {
      if (player_map[i] == NULL) 
      {
        avatar = 'A' + i;
        index = i;
        found_alt = 1;
        debug("Selected alternate avatar '%c'", avatar);
        break;
      }
    }

    if (!found_alt) 
    {
      debug("Login failed: No available avatars.");
      pthread_mutex_unlock(&map_mutex);
      return NULL;
    }
  }

  new_player = (PLAYER *)Malloc(sizeof(PLAYER));
  new_player->avatar = avatar;
  strncpy(new_player->name, name, MAX_NAME_LEN);
  new_player->name[MAX_NAME_LEN] = '\0';
  new_player->score = 0;
  new_player->clientfd = clientfd;
  new_player->tid = pthread_self();
  new_player->ref_count = 0;

  new_player->curr_row = -1;
  new_player->curr_col = -1;
  new_player->curr_gaze = NORTH;
  new_player->in_maze = 0;

  new_player->prev_view = Malloc(sizeof(char) * VIEW_DEPTH * VIEW_WIDTH);
  memset(new_player->prev_view, EMPTY, sizeof(char) * VIEW_DEPTH * VIEW_WIDTH);
  new_player->view_invalid = 1;
  new_player->last_view_depth = 0;

  new_player->got_hit = 0;

  //Recursive mutex for player obj
  pthread_mutexattr_t attr;
  pthread_mutexattr_init(&attr);
  pthread_mutexattr_settype(&attr, PTHREAD_MUTEX_RECURSIVE);
  if (pthread_mutex_init(&new_player->mutex, &attr) != 0) {
    pthread_mutexattr_destroy(&attr);
    Free(new_player);
    pthread_mutex_unlock(&map_mutex);
    debug("FATAL: Player recursive mutex init failed");
    return NULL; 
  }
  pthread_mutexattr_destroy(&attr);

  player_map[index] = new_player;
  debug("Player '%c' (%s) logged in, fd %d, thread %lu",
    avatar, new_player->name, clientfd, new_player->tid);

  pthread_mutex_unlock(&map_mutex);
  return player_ref(new_player, "player login");
}

void player_reset(PLAYER *player)
{
  if (player == NULL) return;

  pthread_mutex_lock(&player->mutex);

  if (player->in_maze) 
  {
    maze_remove_player(player->avatar, player->curr_row, player->curr_col);
    player->in_maze = 0;
  }

  if (maze_set_player_random(player->avatar, &player->curr_row, &player->curr_col)) 
  {
    debug("Failed to re-place player '%c' in maze after reset!", player->avatar);
    pthread_mutex_unlock(&player->mutex);

    debug("Forcing shutdown of client fd %d due to reset failure.", player->clientfd);
    shutdown(player->clientfd, SHUT_RDWR);
    return;
  }

  /* player is set randomly */
  player->in_maze = 1;
  player->curr_gaze = (DIRECTION)(rand() % NUM_DIRECTIONS);
  player->view_invalid = 1;
  debug("Player '%c' reset to (%d, %d), gaze %d", 
    player->avatar, 
    player->curr_row, 
    player->curr_col, 
    player->curr_gaze
  );

  pthread_mutex_unlock(&player->mutex);

  /* Broadcasting to other players */
  broadcast_scores(player);
  player_update_view(player);
  for(int i = 0; i < MAX_PLAYERS; i++) 
  {
    if(player_map[i] != NULL && player_map[i] != player) 
    {
      PLAYER *other_player = player_ref(player_map[i], "update views");
      pthread_mutex_unlock(&map_mutex);

      player_update_view(other_player);

      pthread_mutex_lock(&map_mutex);
      player_unref(other_player, "update views done");
    }
  }
  pthread_mutex_unlock(&map_mutex);
}

void player_logout(PLAYER *player)
{
    if(player == NULL) return;
    debug("logging out player %s: %c", player->name, player->avatar);
    pthread_mutex_lock(&player->mutex);
    if(player->in_maze)
    {
      maze_remove_player(
        player->avatar,
        player->curr_row,
        player->curr_col
      );
      player->in_maze = 0;
    }

    MZW_PACKET score_pkt = {0};
    score_pkt.type = MZW_SCORE_PKT;
    score_pkt.param1 = player->avatar;
    score_pkt.param2 = -1; //Score for removal

    player_send_packet(player, &score_pkt, NULL);
    pthread_mutex_unlock(&player->mutex);

    /* Removing player from global map */
    pthread_mutex_lock(&map_mutex);
    int index = get_player_index(player->avatar);
    if(index >= 0 && player_map[index] == player)
    {
      player_map[index] = NULL;
    }
    else
    {
      debug("Somehow, player %c not found", 
        player->avatar);
    }
    pthread_mutex_unlock(&map_mutex);

    player_unref(player, "player logout");
}

PLAYER *player_get(unsigned char avatar) {
  int index = get_player_index(avatar);
  if (index < 0) return NULL;

  pthread_mutex_lock(&map_mutex);
  PLAYER *player = player_map[index];
  if (player != NULL) {
      player_ref(player, "player_get");
  }
  pthread_mutex_unlock(&map_mutex);
  return player;
}

PLAYER *player_ref(PLAYER *player, char *why) {
  if (player == NULL) return NULL;

  pthread_mutex_lock(&player->mutex);
  player->ref_count++;
  debug("Ref player '%c' (%p), count now %d (reason: %s)",
    player->avatar, player, player->ref_count, why);
  pthread_mutex_unlock(&player->mutex);
  return player;
}

void player_unref(PLAYER *player, char *why) {
  if (player == NULL) return;

  pthread_mutex_lock(&player->mutex);
  player->ref_count--;
  debug("Unref player '%c' (%p), count now %d (reason: %s)", 
    player->avatar, player, player->ref_count, why);

  if (player->ref_count == 0) {
      pthread_mutex_unlock(&player->mutex);
      Free(player->prev_view);
      pthread_mutex_destroy(&player->mutex);
      Free(player);
  } else if (player->ref_count < 0) {
      // This should not happen
      debug("Error: Player '%c' ref_count fell below zero!", player->avatar);
      pthread_mutex_unlock(&player->mutex);
  } else {
      pthread_mutex_unlock(&player->mutex);
  }
}

int player_send_packet(PLAYER *player, MZW_PACKET *pkt, void *data)
{
  if(player == NULL) return -1;
    pthread_mutex_lock(&player->mutex);
    int ret = proto_send_packet(player->clientfd, pkt, data);
    pthread_mutex_unlock(&player->mutex);
    return ret;
}


int player_get_location(PLAYER *player, int *rowp, int *colp, int *dirp)
{
  if(player == NULL) return -1;
  pthread_mutex_lock(&player->mutex);
  if(!player->in_maze)
  {
    pthread_mutex_unlock(&player->mutex);
    return -1;
  }

  if(rowp) *rowp = player->curr_row;
  if(colp) *colp = player->curr_col;
  if(dirp) *dirp = player->curr_gaze;
  pthread_mutex_unlock(&player->mutex);
  return 0;
}

int player_move(PLAYER *player, int dir)
{
  if(player == NULL) return -1;

  pthread_mutex_lock(&player->mutex);
  if(!player->in_maze)
  {
    debug("Player %c not in maze.", player->avatar);
    pthread_mutex_unlock(&player->mutex);
    return -1;
  }

  DIRECTION move;
  if(dir == 1)
  {
    move = player->curr_gaze;
  }
  else if(dir == -1)
  {
    move = REVERSE(player->curr_gaze);
  }
  else
  {
    debug("invalid dir: %d", dir);
    pthread_mutex_unlock(&player->mutex);
    return -1;
  }

  int status = maze_move(
    player->curr_row, 
    player->curr_col, 
    move
  );

  if(status)
  {
    debug("Player %c move failed", player->avatar);
    pthread_mutex_unlock(&player->mutex);
    return status;
  }

  /* Successfully moved! */
  player->curr_row += dir_offset[move][0];
  player->curr_col += dir_offset[move][1];

  debug("Player %c moved to (%d, %d)", 
    player->avatar, player->curr_row, player->curr_col);

  pthread_mutex_unlock(&player->mutex);

  pthread_mutex_lock(&map_mutex);
  for(int i = 0; i < MAX_PLAYERS; i++)
  {
    if(player_map[i] != NULL)
    {
      PLAYER *p_to_update = player_ref(player_map[i], "update_view");
      pthread_mutex_unlock(&map_mutex);
      player_update_view(p_to_update);

      pthread_mutex_lock(&map_mutex);
      player_unref(p_to_update, "update_view_done");
    }
  }
  pthread_mutex_unlock(&map_mutex);
  return 0;
}

void player_rotate(PLAYER *player, int dir)
{
  if(player == NULL || !player->in_maze) return;

  pthread_mutex_lock(&player->mutex);

  if(dir == 1)
  {
    player->curr_gaze = TURN_LEFT(player->curr_gaze);
  }
  else if(dir == -1)
  {
    player->curr_gaze = TURN_RIGHT(player->curr_gaze);
  }
  else
  {
    debug("Player %c invalid rotate", player->avatar);
    pthread_mutex_unlock(&player->mutex);
    return;
  }

  player->view_invalid = 1;

  pthread_mutex_unlock(&player->mutex);
  player_update_view(player);
}

void player_fire_laser(PLAYER *player)
{
  if(player == NULL || !player->in_maze) return;
  PLAYER *target_player = NULL;

  pthread_mutex_lock(&player->mutex);

  OBJECT target_avatar = maze_find_target(
    player->curr_row,
    player->curr_col,
    player->curr_gaze
  );

  if(IS_AVATAR(target_avatar))
  {
    target_player = player_get(target_avatar);

    if(target_player != NULL)
    {
      if(target_player == player)
      {
        debug("Somehow you tried to shoot yourself?");
        player_unref(target_player, "tried to shoot self");
        target_player = NULL;
      }
      else
      {
        debug("Player %c hit playerr %c", 
          player->avatar, 
          target_avatar);
        
        pthread_mutex_lock(&player->mutex);
        player->score++;
        debug("Player %c now has %d points", player->avatar, player->score);
        pthread_mutex_unlock(&player->mutex);

        broadcast_scores(player);

        /* Mark as hit */
        pthread_mutex_lock(&target_player->mutex);
        target_player->got_hit = 1;
        pthread_t target_tid = target_player->tid;
        pthread_mutex_unlock(&target_player->mutex);

        if(pthread_kill(target_tid, SIGUSR1) != 0)
        {
          perror("pthread kill failed to send SIGUSR1");
          debug("failed to send");
        }
        else
        {
          debug("Sent SIGUSR1 to thread %lu", target_tid);
        }
        player_unref(target_player, "fire laser done");
      }
    }
    else
    {
      debug("Laser hit avatar but player not found, possibly race");
    }
  }
  else
  {
    debug("Player %c fired at a wall", player->avatar);
  }
}

void player_invalidate_view(PLAYER *player) {
  if (player == NULL) return;
  pthread_mutex_lock(&player->mutex);
  player->view_invalid = 1;
  debug("Invalidated view for player '%c'", player->avatar);
  pthread_mutex_unlock(&player->mutex);
}

void player_update_view(PLAYER *player)
{
  if(player == NULL) return;
  pthread_mutex_lock(&player->mutex);
  if(!player->in_maze)
  {
    if(player->view_invalid)
    {
      MZW_PACKET clear_pkt = { .type = MZW_CLEAR_PKT };
      player_send_packet(player, &clear_pkt, NULL);
      player->last_view_depth = 0;
      memset(player->prev_view, EMPTY, sizeof(char) * VIEW_DEPTH * VIEW_WIDTH);
      player->view_invalid = 0;
      debug("Sent CLEAR to player '%c' (not in maze)", player->avatar);
    }
    pthread_mutex_unlock(&player->mutex);
    return;
  }
  char view_buffer[VIEW_DEPTH][VIEW_WIDTH];
  VIEW *current_view = (VIEW *)&view_buffer;
  int current_depth = maze_get_view(
    current_view,
    player->curr_row,
    player->curr_col,
    player->curr_gaze,
    VIEW_DEPTH
  );

  if(player->view_invalid)
  {
    MZW_PACKET clear_pkt = { .type = MZW_CLEAR_PKT };
    player_send_packet(player, &clear_pkt, NULL);
    debug("Sent clear to player %c", player->avatar);

    for(int d = 0; d < current_depth; d++)
    {
      for(int w = 0; w < VIEW_WIDTH; w++)
      {
        MZW_PACKET show_pkt = {
          .type = MZW_SHOW_PKT,
          .param1 = (*current_view)[d][w],
          .param2 = d,
          .param3 = w
        };
        gettimeofday(
          (struct timeval *)&show_pkt.timestamp_sec,
          NULL
        ); //sets timestamp
        player_send_packet(player, &show_pkt, NULL);
      }
    }
    player->view_invalid = 0;
  }
  else
  {
    int max_comp_depth = current_depth;
    if(player->last_view_depth > max_comp_depth)
    {
      max_comp_depth = player->last_view_depth;
    }
    int incr_packet_sent = 0;
    for(int d = 0; d < max_comp_depth; d++)
    {
      for(int w = 0; w < VIEW_WIDTH; w++)
      {
        OBJECT curr_obj = (d < current_depth) 
          ? (*current_view)[d][w] 
          : EMPTY;
        OBJECT last_obj = (d < player->last_view_depth) 
          ? (*player->prev_view)[d][w] 
          : EMPTY;
        
        if(curr_obj != last_obj)
        {
          MZW_PACKET show_pkt = {
            .type = MZW_SHOW_PKT,
            .param1 = curr_obj,
            .param2 = d,
            .param3 = w
          };
          player_send_packet(player, &show_pkt, NULL);
          incr_packet_sent = 1;
        }
      }
    }
    if(incr_packet_sent)
    {
      debug("Sent incr view update to player %c", player->avatar);
    }
  }

  memcpy(player->prev_view, current_view, sizeof(char) * VIEW_DEPTH * VIEW_WIDTH);

  pthread_mutex_unlock(&player->mutex);
}

void player_check_for_laser_hit(PLAYER *player)
{
  if (player == NULL) return;

  pthread_mutex_lock(&player->mutex);

  if(player->got_hit)
  {
    debug("Player %c processing hit ",player->avatar);
    player->got_hit = 0;

    int was_in_maze = player->in_maze;
    OBJECT avatar_hit = player->avatar;
    int old_row = player->curr_row;
    int old_col = player->curr_col;

    if(was_in_maze)
    {
      /* Remove player from maze */
      player->in_maze = 0;
      pthread_mutex_unlock(&player->mutex);
      maze_remove_player(avatar_hit, old_row, old_col);

      /* Update views for all players */
      pthread_mutex_lock(&map_mutex);
      
      for(int i = 0; i < MAX_PLAYERS; i++)
      {
        if(player_map[i] != NULL)
        {
          PLAYER *p_to_update = player_ref(player_map[i], "view for laser hit");
          pthread_mutex_unlock(&map_mutex);

          player_update_view(p_to_update);

          pthread_mutex_lock(&map_mutex);
          player_unref(player_map[i], "view for laser hit done");
        }
      }

      pthread_mutex_unlock(&map_mutex);
    }
    else
    {
      pthread_mutex_unlock(&player->mutex);
    }

    /* Send ALERT to hit player */
    MZW_PACKET alert_pkt = { .type = MZW_ALERT_PKT };
    gettimeofday((struct timeval *)&alert_pkt.timestamp_sec, NULL);
    player_send_packet(player, &alert_pkt, NULL);

    /* Sleep for a couple seconds then reset */
    debug("Player %c in purgatory", player->avatar);
    Sleep(PURGATORY);
    debug("Player %c coming back", player->avatar);
    player_reset(player);
    return;
  }
  pthread_mutex_unlock(&player->mutex);
}

void player_send_chat(PLAYER *player, char *msg, size_t len)
{
  return;
}