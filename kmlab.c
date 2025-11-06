#define LINUX

#include <linux/module.h>
#include <linux/kernel.h>
// putting this here to get rid of the warning
int get_cpu_use(int pid, unsigned long *cpu_use);
#include "kmlab_given.h"
#include <linux/init.h>
#include <linux/proc_fs.h>
#include <linux/uaccess.h>
#include<linux/slab.h>
#include <linux/list.h>
#include <linux/spinlock.h>
#include <linux/timer.h>
#include <linux/workqueue.h>


// Include headers as needed ...


MODULE_LICENSE("GPL");
MODULE_AUTHOR("Norton"); // Change with your lastname
MODULE_DESCRIPTION("CPTS360 KM PA");

#define DEBUG 1
#define KMLAB_DIR "kmlab"
#define KMLAB_FILE "status"
#define READBUF_SIZE 4096
#define WRITEBUF_SIZE 256

// store per process data (you may modify it as needed)
typedef struct {
    struct list_head list;
    unsigned int pid;
    unsigned long cpu_time;
} proc_list;



// Global variables as needed ...
static struct proc_dir_entry *kmlab_dir; // directory
static struct proc_dir_entry *kmlab_file; // status file

static LIST_HEAD(proc_list_head);
static spinlock_t list_lock;

// timer and workqueue stuff for updating
static struct timer_list timer;
static struct workqueue_struct *kmlab_wq;
static DECLARE_WORK(kmlab_work, NULL);
// declarations
static ssize_t kmlab_write(struct file *file, const char __user *ubuf, size_t len, loff_t *posp);
static ssize_t kmlab_read(struct file *file, char __user *ubuf, size_t len, loff_t *ppos);
static void kmlab_work_fn(struct work_struct *ws);
static void kmlab_timer_fn(struct timer_list *timer);

int __init kmlab_init(void);
void __exit kmlab_exit(void);



//Linear search for a PID in the global list. it does not lock inside, called must do that
static proc_list * find_rec_nolock(unsigned int pid) {
    proc_list * p;
    list_for_each_entry(p, &proc_list_head, list) {
        if(p->pid == pid) {
            return p;
        }

    }
    return NULL;

}

// grabs the proc file so the read goes to the read and write goes to write
static const struct proc_ops kmlab_file_ops = {
    .proc_read = kmlab_read,
    .proc_write = kmlab_write,
};





// uses what the pid and tracks it
static ssize_t kmlab_write(struct file *f, const char __user *ubuf, size_t len, loff_t *posp) {
    char kmlab_buf[WRITEBUF_SIZE];
    unsigned int pid = 0;
    proc_list * rec;
    // validate the input
    if (len ==0 || len >= WRITEBUF_SIZE) {
        return -EINVAL;
    }
    // copy from user space
    if (copy_from_user(kmlab_buf, ubuf, len)) {
        return -EFAULT;
    }
    //null terminate a string
    kmlab_buf[len] = '\0';

    // parse the pid
    if (sscanf(kmlab_buf, "%u", &pid) != 1 || pid == 0) {
        return -EINVAL;
    }
    // add the pid so it can be tracked
    spin_lock_irq(&list_lock);
    rec = find_rec_nolock(pid);
    if (!rec) {
        rec = kmalloc(sizeof(*rec), GFP_KERNEL);
        if (!rec) {
            spin_unlock_irq(&list_lock);
            return -ENOMEM;
        }
        rec->pid = pid;
        rec->cpu_time = 0;
        INIT_LIST_HEAD(&rec->list);
        list_add_tail(&rec->list, &proc_list_head);
    }
    spin_unlock_irq(&list_lock);
    return len;

}

static ssize_t kmlab_read(struct file *file, char __user *ubuf, size_t len, loff_t *ppos) {
    char *out;
    size_t out_len = 0;
    proc_list * p;

    if (*ppos > 0) {
        return 0;
    }
    // temp buffer
    out = kmalloc(READBUF_SIZE, GFP_KERNEL);
    if (!out) {
        return -ENOMEM;
    }
    //builds the output text under the lock
    spin_lock_irq(&list_lock);
    list_for_each_entry(p, &proc_list_head, list) {
        out_len += snprintf(out + out_len, READBUF_SIZE - out_len, "%u: %lu\n", p->pid, p->cpu_time);
        if (out_len >= READBUF_SIZE - 32) {
            break;
        }
    }
    spin_unlock_irq(&list_lock);
    // copy to the user
    if (copy_to_user(ubuf, out, out_len)) {
        kfree(out); // free my boy
        return -EFAULT;
    }
    kfree(out); // free my boy
    *ppos = out_len; // use the  marked stuff
    return out_len;






}

// updates the cpu usage for teach pid
static void kmlab_work_fn(struct work_struct *ws) {
    proc_list * p, *tmp;
    unsigned long value;

    spin_lock_irq(&list_lock);
    list_for_each_entry_safe(p, tmp, &proc_list_head, list) {
        if (get_cpu_use(p->pid, &value) ==0) {
            p->cpu_time = value;
        }
        else {
            list_del(&p->list);
            kfree(p);
        }
    }
    spin_unlock_irq(&list_lock);
}

//timer callback that queues the work function

static void kmlab_timer_fn(struct timer_list *t) {
    if (kmlab_wq) {
        queue_work(kmlab_wq, &kmlab_work);

        mod_timer(&timer, jiffies + msecs_to_jiffies(5000));
    }
}




// kmlab_init - Called when the module is loaded
int __init kmlab_init(void)
{
   #ifdef DEBUG
   pr_info("KMLAB MODULE LOADING\n");
   #endif
   // Insert your code here ...
    spin_lock_init(&list_lock);
    // create the kmlab directory
    kmlab_dir = proc_mkdir(KMLAB_DIR, NULL);
    if (!kmlab_dir) {
        pr_err("kmlab: proc_mkdir failed\n");
        return -ENOMEM;
    }
    // make the status file
    kmlab_file = proc_create(KMLAB_FILE, 0666, kmlab_dir, &kmlab_file_ops);
    if (!kmlab_file) {
        pr_err("kmlab: proc_create failed\n");
        remove_proc_subtree(KMLAB_DIR, NULL);
        return -ENOMEM;
    }
    //allocates the work queuueue for updating
    kmlab_wq = alloc_workqueue("kmlab_wq", WQ_UNBOUND | WQ_HIGHPRI, 0);
    if (!kmlab_wq) {
        remove_proc_subtree(KMLAB_DIR, NULL);
        return -ENOMEM;
    }

    // make the work item and the timer for it
    INIT_WORK(&kmlab_work, kmlab_work_fn);
    timer_setup(&timer, kmlab_timer_fn, 0);
    mod_timer(&timer, jiffies + msecs_to_jiffies(5000));

    #ifdef DEBUG

   
   pr_info("KMLAB MODULE LOADED\n");
#endif
   return 0;   
}

// kmlab_exit - Called when the module is unloaded
void __exit kmlab_exit(void)
{
   #ifdef DEBUG
   pr_info("KMLAB MODULE UNLOADING\n");
   #endif
   // Insert your code here ...
    del_timer_sync(&timer);
    if (kmlab_wq) {
        flush_workqueue(kmlab_wq);
        destroy_workqueue(kmlab_wq);
        kmlab_wq = NULL;
    }


    proc_list *p, *tmp;
    // remove da files
    remove_proc_subtree(KMLAB_DIR, NULL);

    spin_lock_irq(&list_lock);
    list_for_each_entry_safe(p, tmp, &proc_list_head, list) {
        list_del(&p->list);
        kfree(p); // free my lad

    }
    spin_unlock_irq(&list_lock);

   
   

   pr_info("KMLAB MODULE UNLOADED\n");
}

// Register init and exit functions
module_init(kmlab_init);
module_exit(kmlab_exit);
