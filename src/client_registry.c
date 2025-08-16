#include <semaphore.h>
#include <pthread.h>

#include "client_registry.h"
#include "csapp.h"
#include "debug.h"

#define MAX_CLIENTS 1024

struct client_registry
{
  int fds[MAX_CLIENTS];
  int count;
  pthread_mutex_t mutex;
  sem_t empty_sem;
};

CLIENT_REGISTRY *client_registry;

CLIENT_REGISTRY *creg_init()
{
  CLIENT_REGISTRY *cr = Malloc(sizeof(CLIENT_REGISTRY));
  cr->count = 0;
  for(int i = 0; i < MAX_CLIENTS; i++)
  {
    cr->fds[i] = -1;
  }

  if (pthread_mutex_init(&cr->mutex, NULL) < 0)
  {
    debug("pthread initialization didn't work");
    Free(cr);
    return NULL;
  }
  Sem_init(&cr->empty_sem, 0, 0);

  debug("initialized client registry");
  return cr;
}

void creg_fini(CLIENT_REGISTRY *cr)
{
  pthread_mutex_lock(&cr->mutex);
  if(cr->count != 0) debug("Finalizing client registry while count is %d", cr->count);
  pthread_mutex_unlock(&cr->mutex);

  pthread_mutex_destroy(&cr->mutex);
  sem_destroy(&cr->empty_sem);
  Free(cr);
  debug("finalized client registry");
}

void creg_register(CLIENT_REGISTRY *cr, int fd)
{
  if(pthread_mutex_lock(&cr->mutex) < 0)
  {
    debug("pthread locking didn't work");
    return;
  }

  for(int i = 0; i < MAX_CLIENTS; i++)
  {
    if(cr->fds[i] == -1)
    {
      cr->fds[i] = fd;
      cr->count++;
      debug("Registered client fd %d (count = %d)", fd, cr->count);
      if(pthread_mutex_unlock(&cr->mutex) < 0)
        debug("pthread unlocking didn't work");
      
      return;
    }
  }

  debug("Failed to register client: registry full");
  if(pthread_mutex_unlock(&cr->mutex) < 0)
  {
    debug("pthread unlocking didn't work");
  }
}

void creg_unregister(CLIENT_REGISTRY *cr, int fd)
{
  if(pthread_mutex_lock(&cr->mutex) < 0)
  {
    debug("pthread locking didn't work");
    return;
  }

  for(int i = 0; i < MAX_CLIENTS; i++)
  {
    if(cr->fds[i] == fd)
    {
      cr->fds[i] = -1;
      cr->count--;
      debug("Unregistered client fd %d (count = %d)", fd, cr->count);

      if(cr->count == 0)
      {
        debug("Client count reached zero, posting to semaphore");
        V(&cr->empty_sem);
      }
      if(pthread_mutex_unlock(&cr->mutex) < 0)
        debug("pthread unlocking didn't work");
      
      return;
    }
  }

  debug("Attempted to unregister unknown fd %d", fd);
  if(pthread_mutex_unlock(&cr->mutex) < 0)
    debug("pthread unlocking didn't work");
  
}

void creg_wait_for_empty(CLIENT_REGISTRY *cr)
{
  if(cr == NULL) return;
  if(pthread_mutex_lock(&cr->mutex) < 0)
  {
    debug("pthread locking didn't work");
    return;
  }

  if(cr->count == 0)
  {
    if(pthread_mutex_unlock(&cr->mutex) < 0)
      debug("pthread unlocking didn't work");
    
    return;
  }

  debug("Waiting for client registry to become empty");
  if(pthread_mutex_unlock(&cr->mutex) < 0)
  {
    debug("pthread unlocking didn't work");
    return;
  }

  P(&cr->empty_sem);
  debug("CR is now empty");
}
void creg_shutdown_all(CLIENT_REGISTRY *cr)
{
  if(cr == NULL) return;

  if(pthread_mutex_lock(&cr->mutex) < 0)
  {
    debug("pthread locking didn't work");
    return;
  }
  
  debug("Shutting down all client connections");
  for(int i = 0; i < MAX_CLIENTS; i++)
  {
    if(cr->fds[i] != -1)
    {
      debug("Shutting down client fd %d", cr->fds[i]);
      shutdown(cr->fds[i], SHUT_RD);
    }
  }
  
  if(pthread_mutex_unlock(&cr->mutex) < 0)
  {
    debug("pthread unlocking didn't work");
    return;
  }
}