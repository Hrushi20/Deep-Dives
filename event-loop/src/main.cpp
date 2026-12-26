#include <iostream>
#include "coroutine"

class Task {
  public:
    class promise_type {
      Task get_return_object(){
        return {std::coroutine_handle<promise_type>::from_promise(*this)};
      }
      std::suspend_always initial_suspend(){};
      std::suspend_always final_suspend(){};
      void return_void(){};
      void unhandled_excpetion(){};
    };

    std::coroutine_handle<promise_type> h;
};


int main() {
    std::cout << "Event loop initialized.\n";
    std::coroutine_handle<> c;



    return 0;
}
