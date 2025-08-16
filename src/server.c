#include "csapp.h"
#include "client_registry.h"
#include "protocol.h"
#include "player.h"
#include "debug.h"
#include "server.h"

int debug_show_maze = 1;

void *mzw_client_service(void *argp)
{
  int connfd = *((int *) argp);
  Free(argp);
  pthread_t id = Pthread_self();
  Pthread_detach(id);
  creg_register(client_registry, connfd);

  PLAYER *player = NULL;
  int logged_in = 0;
  MZW_PACKET req; //packed headers for received headers
  void *payload = NULL; 

  while(1)
  {
    if(payload)
    {
      Free(payload);
      payload = NULL;
    }
    int recv_status = proto_recv_packet(connfd, &req, &payload);
    if(recv_status != 0)
    {
      debug("Thread %lu: recv error or EOF (errno =%d: %s)",
      id, errno, strerror(errno));
      break;
    }

    if(!logged_in)
    {
      if(req.type == MZW_LOGIN_PKT)
      {
        char avatar = req.param1;
        char *name = (char *)payload;
        if (name == NULL) name = "Anonymous";
        
        debug("Thread %lu, processing Login", id);

        PLAYER *p = player_login(connfd, avatar, name);
        if(p)
        {
          logged_in = 1;
          debug("Thread %lu, LOGIN successful", id);
          player = p;
          MZW_PACKET ready = { .type = MZW_READY_PKT };
          if(proto_send_packet(connfd, &ready, NULL) != 0)
            debug("Error sending ready packets from Thread %lu", id);

          player_reset(player);
        }
        else
        {
          debug("Thread %lu Login failed", id);

          MZW_PACKET inuse = { .type = MZW_INUSE_PKT };
          if(proto_send_packet(connfd, &inuse, NULL) != 0)
            debug("Error sending inuse packets from Thread %lu", id);
        }
      }
      else
      {
        debug("Thread %lu dropped a packet pre-login", id);
      }
    }
    else
    {
      player_check_for_laser_hit(player);
      switch(req.type)
      {
        case MZW_MOVE_PKT:
          debug("Thread %lu: MOVE", id);
          player_move(player, req.param1);
          break;

        case MZW_TURN_PKT:
          debug("Thread %lu: TURN", id);
          player_rotate(player, req.param1);
          break;
        
        case MZW_FIRE_PKT:
          debug("Thread %lu: FIRE", id);
          player_fire_laser(player);
          break;

        case MZW_REFRESH_PKT:
          debug("Thread %lu: REFRESH", id);
          player_invalidate_view(player);
          player_update_view(player);
          break;

        case MZW_SEND_PKT:
          debug("Thread %lu: SEND CHAT", id);
          player_send_chat(player, (char *)payload, req.size);
          break;

        case MZW_LOGIN_PKT:
        default:
          debug("Thread %lu: LOGIN OR UNKNOWN(SHOULD IGNORE)", id);
          break;
      }
    }
  }

  if(player != NULL)
  {
    debug("Thread %lu: Logging out player from fd: %d", id, connfd);
    player_logout(player);
  }
  creg_unregister(client_registry, connfd);
  Close(connfd);

  debug("Thread %lu: Exitting", id);
  return NULL;
}