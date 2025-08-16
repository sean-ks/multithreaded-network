#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string.h>
#include <signal.h>
#include <unistd.h>
#include <errno.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <fcntl.h>


#include "csapp.h"
#include "client_registry.h"
#include "maze.h"
#include "player.h"
#include "debug.h"
#include "server.h"

static void terminate(int status);

static char *default_maze[] = {
  "******************************",
  "***** %%%%%%%%% &&&&&&&&&&& **",
  "***** %%%%%%%%%        $$$$  *",
  "*           $$$$$$ $$$$$$$$$ *",
  "*##########                  *",
  "*########## @@@@@@@@@@@@@@@@@*",
  "*           @@@@@@@@@@@@@@@@@*",
  "******************************",
  NULL
};

/* Helper functions for Maze */
static char **read_maze_template(const char *mtf);
static void free_maze_template(char **template);


static void sighup_handler(int signum)
{
    terminate(EXIT_SUCCESS);
}

int main(int argc, char* argv[]){
    int listenfd;
    int opt;
    char *port = NULL;
    char *maze_template_path = NULL;
    char **maze_template = default_maze;
    pthread_t tid;
    struct sockaddr_storage clientaddr;
    socklen_t clientlen;

    while((opt = getopt(argc, argv, "p:t:")) != -1)
    {
      switch(opt)
      {
        case 'p':
          port = optarg;
          break;
        case 't':
          maze_template_path = optarg;
          break;
        default:
          fprintf(stderr, "More to implement later");
          exit(EXIT_FAILURE);
      }
    }

    if (port == NULL)
    {
      fprintf(stderr, "no port");
      exit(EXIT_FAILURE);
    }

    if(maze_template_path != NULL)
    {
      maze_template = read_maze_template(maze_template_path);
      if(maze_template == NULL)
      {
        fprintf(stderr, "Failed to read custom map, using default\n");
        maze_template = default_maze;
      }
    }

    Signal(SIGHUP, sighup_handler);

    client_registry = creg_init();
    maze_init(maze_template); 
    player_init();
    debug_show_maze = 1;  // Show the maze after each packet.

    // TODO: Set up the server socket and enter a loop to accept connections
    // on this socket.  For each connection, a thread should be started to
    // run function mzw_client_service().  In addition, you should install
    // a SIGHUP handler, so that receipt of SIGHUP will perform a clean
    // shutdown of the server.

    listenfd = Open_listenfd(port);
    while(1)
    {
      clientlen = sizeof(struct sockaddr_storage);
      int *connfdp = Malloc(sizeof(int));
      *connfdp = Accept(listenfd, (SA *)&clientaddr, &clientlen);
      debug("Accepted connection (%d)", *connfdp);

      Pthread_create(&tid, NULL, mzw_client_service, connfdp);
    }

    terminate(EXIT_FAILURE);
}

/*
 * Function called to cleanly shut down the server.
 */
void terminate(int status) {
    // Shutdown all client connections.
    // This will trigger the eventual termination of service threads.
    creg_shutdown_all(client_registry);
    
    debug("Waiting for service threads to terminate...");
    creg_wait_for_empty(client_registry);
    debug("All service threads terminated.");

    // Finalize modules.
    creg_fini(client_registry);
    player_fini();
    maze_fini();

    debug("MazeWar server terminating");
    exit(status);
}

static char **read_maze_template(const char *mtf)
{
  FILE *fp = Fopen(mtf, "r");
  char **template = NULL;
  char *line = NULL;
  size_t len = 0;
  ssize_t read_len;

  int num_rows = 0;
  int num_cols = -1;

  /* Check num col and num rows to dynamically allocate memory*/
  while((read_len = getline(&line, &len, fp)) != -1)
  {
    if(read_len > 0 && line[read_len - 1] == '\n')
    {
      line[read_len - 1] = '\0';
      read_len--;
    }

    if(num_cols == -1) num_cols = read_len; //first line
    else if(num_cols != read_len)
    {
      fprintf(stderr, "inconsistent line length\n");
      Free(line);
      Fclose(fp);
      return NULL;
    }

    num_rows++;
  }
  Free(line);

  if(num_rows == 0 || num_cols <= 0)
  {
    fprintf(stderr,"invalid maze\n");
    Fclose(fp);
    return NULL;
  }

  template = (char **)Malloc(sizeof(char *) * (num_rows + 1));
  Rewind(fp);
  line = NULL;
  len = 0;
  int current_row = 0;
  while((read_len = getline(&line, &len, fp)) != -1 
    && current_row < num_rows)
  {
    template[current_row] = (char *)Malloc(strlen(line) + 1);
    strcpy(template[current_row], line);
    current_row++;
  }
  Free(line);
  Fclose(fp);

  template[num_rows] = NULL;
  return template;
}

static void free_maze_template(char ** template)
{
  if(template == NULL || template == default_maze)
  {
    return;
  }
  size_t i = 0;
  while(template[i] != NULL) Free(template[i++]);
  
  Free(template);
}