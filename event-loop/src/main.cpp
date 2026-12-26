#include <iostream>
#include <unistd.h>
#include <fcntl.h>
#include <vector>
import event_loop;


// To interleaving threads.
// int main(){
//
//   Scheduler sched;
//
//
//   sched.spawn([](Scheduler& s){
//     std::cout << "Hello world" << std::endl;
//   });
//
//   sched.spawn([](Scheduler& s){
//     std::cout << "Hello 1" << std::endl;
//     s.yield();
//     std::cout << "Hello 2" << std::endl;
//     s.yield();
//     std::cout << "Hello 3" << std::endl;
//   });
//
//   sched.spawn([](Scheduler& s){
//     std::cout << "Hello Hrushi" << std::endl;
//   });
//
//
//   return 0;
// }
//
//
// Write bytes more than the pipe size so writes block.
// Read bytes so it waits until data written to read buffer.
int main(){

  Scheduler s;

  int fd[2];
  int res = pipe2(fd, O_NONBLOCK);
  int read_fd = fd[0];
  int write_fd = fd[1];

  if(res != 0){
    std::perror("Failed to open pipe2");
    return -1;
  }

  // Reader
  s.spawn([&](Scheduler& sched){
      std::cout << "Inside the Read Thread "  << std::endl;

      int count = 0;
      char bytes[1024];

      int n;
      while(true){
        n = sched.async_read(read_fd, bytes, sizeof(bytes));

        if(n == 0){
          break;
        }
        if(n > 0){
          std::cout << "Read Bytes: " << n << std::endl;
          count += n;
        } else {
          std::perror("Couldn't Read");
          break;
        }
      }

      std::cout << "Data Read: " << count << std::endl;
      std::cout << "Finished Reading " << std::endl;
      close(read_fd);
  });

  // Writer
  s.spawn([&](Scheduler& sched){
      std::cout << "Inside the Write Thread "  << std::endl;

      std::vector<char> bytes(256 * 1024, 'A');

      int n;
      int offset = 0;
      while(true){
        n = sched.async_write(write_fd, bytes.data() + offset, bytes.size() - offset);

        if(n < 0){
          std::perror("Failed to write");
          break;
        }

      offset += n;
        if(n > 0 && offset == 256 * 1024){
          std::cout<< "Finished Writing"  << std::endl;
          break;
        }
        std::cout << "Written Bytes: " << n << std::endl;
      }


      close(write_fd);
  });

  s.run();


  return 0;
}
