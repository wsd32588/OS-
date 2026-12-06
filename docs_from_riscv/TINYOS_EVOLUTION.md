# TinyOS 改造路线图

更新：2026-12-06。

> 快速导航：[TinyOS 架构与函数索引](tinyos/TINYOS_ARCHITECTURE.md)

本文件只维护路线、批次入口和仍然有效的限制。每个完整批次使用一份独立文档，目标、接口、修改、验证和问答都在对应文件中持续更新。

## 第一版的完成范围

第一版做完两件事。以 rCore 第三版第 1 至第 9 章为参考，把 TinyOS 的功能主线推进到 I/O 设备管理，并完成冻结文档 S1 的基础架构。第 1 至第 4 章已有学习记录，第 5 至第 9 章按章节梳理运行模型，再用 TinyOS 补齐与本项目有关的能力。教程源码和习题用来对照机制，TinyOS 的实现与验收留在本仓库的批次里。 [rCore 第三版目录](https://rcore-os.cn/rCore-Tutorial-Book-v3/) · [已有学习总结](rcore/README.md)

| rCore 主题 | TinyOS 当前进度与第一版方向 |
| --- | --- |
| 第 1 至第 6 章 · 启动、用户态、调度、地址空间、进程、文件系统 | TinyOS 已有相应主线。复用现有构建和回归作为基础架构迁移的行为基线。 |
| 第 7 章 · IPC 与 I/O 重定向 | 已有标准 FD、输入重定向和管道 FD。先完成 shell 的单个 `|`，再按章节梳理信号涉及的进程行为，具体实现范围另定。 |
| 第 8 章 · 并发 | 先让同进程的真实线程共享 FD 表和地址空间，并各自保留执行栈和现场。验收首次线程结束后共享资源仍可使用，最后一条线程结束后才发布进程退出结果。同步原语按实际的等待与唤醒场景接入。 |
| 第 9 章 · I/O 设备管理 | UART 接收中断已接入真实控制台读取。B65 验证空读阻塞、中断入队、唤醒重试和写回后出队。 [B65 验收](tinyos/BATCH65_BLOCKING_CONSOLE_READ.md#验收结果2026-12-06) |

架构验收沿用既有 `fork`、`spawn`、`exec`、`waitpid`、文件和管道行为，并明确 `Process`、真实线程、局部 `Bind`、线程私有资源与事件分派的职责。B64 完成 UART 接收中断后先收口对象边界，B65 接入控制台阻塞读取。 [B64 后的重构顺序](tinyos/OBJECT_MODEL_MIGRATION.md#4-b64-后的重构顺序)

冻结文档 §5.1 的原生 C++ 编译与系统自举继续保留为长期目标。虚拟线程批次执行、隔离与恢复（S2/S3），以及 §5.2 起的编译器设计与工具链（S4）留待后续独立推进。

2026-12-02 记录了 S2/S3 的首个实验计划，从 MathLab 宿主分块验证按批派发、负载调整与中止恢复。 [虚线程批次设计快照](tinyos/VIRTUAL_THREAD_BATCH_PLAN.md)

## 当前状态

第七章 [B58 单管道](tinyos/BATCH58_SHELL_PIPE.md) 已完成固定 P0 和三题归档。连续六次管道和两个子进程的收集均已复验。TinyOS 第七章在 B58 收尾。章后构建、用户程序、公共接口和内存与执行体边界均通过验收。[B59 内核堆](tinyos/BATCH59_KERNEL_HEAP.md) 已通过固定 P0。 [工程迁移方案](tinyos/POST_CH7_MIGRATION.md)

第八章已用正式 syscall 25 验证同进程线程创建、共享 FD 和栈复用。[BATCH55](tinyos/BATCH55_WAITTID.md#固定-p0-结果) 的非阻塞 `waittid` 通过固定 P0，旧任务槽复用后仍可按原 TID 收集结果。三道理解题已归档。

[BATCH56](tinyos/BATCH56_BLOCKING_WAITTID.md#固定-p0-结果) 的阻塞等待通过固定 P0，线程退出后按目标 TID 唤醒等待者并交付结果。三道理解题已归档。

[BATCH57](tinyos/BATCH57_PROCESS_MUTEX.md) 的进程内互斥锁已通过固定 P0。解锁后等待者醒来重试，持锁者退出后等待者收到错误。三道理解题已归档。

第六章验收后已收拢 `mm`、`task`、`fs` 的共用逻辑。进程通过 `UserAddressSpace::empty()` 检查地址空间资源，FD 系统调用共用调度入口，磁盘 `open` 和 `exec` 使用同一套文件定位。宿主、进程和 B49 至 B51 回归通过。[收尾记录](../MEMORY.MD#第六章收尾整理2026-11-26)

[BATCH52 用 `ls /disk` 列出磁盘根目录](tinyos/BATCH52_LIST_DISK_ROOT.md) 的存储扩展已通过固定 P0，三题已归档。

[BATCH51 从磁盘执行用户 ELF](tinyos/BATCH51_EXEC_DISK_ELF.md) 已通过固定 P0，TinyOS 的第六章存储主线收尾。19、20 号沿用原路径 exec，复用跨扇区读取与已有 ELF 装载器。

[BATCH50 跨扇区读取普通文件](tinyos/BATCH50_CROSS_SECTOR_FILE_READ.md) 已通过固定 P0，并归档三题。普通文件按 inode 记录的连续数据扇区读取，正式 shell 精确读回 520 字节。

[BATCH49 用户态创建和首次写入](tinyos/BATCH49_USER_DISK_WRITE.md) 已通过固定 P0，并归档三题。可写挂载下用户程序经 FD 创建文件并写入，重启后由正式 shell 只读读回。

[BATCH48 从 shell 读取磁盘文件](tinyos/BATCH48_SHELL_DISK_INPUT.md) 已通过正式启动验收，并归档三道理解题。通过 `DISK_FS=1` 挂载只读盘，沿用现有 shell 的输入重定向。

[BATCH47 通过用户 FD 读取磁盘文件](tinyos/BATCH47_READ_ONLY_DISK_FD.md) 已通过宿主与 QEMU 验收，并归档三道理解题。隔离启动中用户通过 `/disk/new` 打开只读磁盘 FD，沿用现有 `open/read/close`。

[BATCH46 首次写入空普通文件](tinyos/BATCH46_WRITE_EMPTY_DISK_FILE.md) 已通过宿主和 QEMU 验收，并归档三道理解题。给已创建的空文件分配一个数据扇区，写回位图和内容后更新 inode，重启按名读回。

[BATCH45 在根目录创建空文件](tinyos/BATCH45_CREATE_EMPTY_ROOT_FILE.md) 已通过宿主和 QEMU 验收，并归档三道理解题。分配 inode、初始化记录和追加目录项后，以根 inode 长度更新发布名字。

[BATCH44 从 inode 位图分配编号](tinyos/BATCH44_INODE_BITMAP.md) 已通过固定 P0 并归档三题。隔离 QEMU 写回编号 1 后，另一台只读 QEMU 在内存副本试分配得到 2，见第 5、6 节。

[BATCH43 初始化并写回空文件 inode](tinyos/BATCH43_INITIALIZE_DISK_INODE.md) 已通过固定 P0 并归档三题。正常退出后用另一台 QEMU 重新读出已写入的空文件 inode，见第 5、6 节。

[BATCH42 从根目录按文件名查找 inode](tinyos/BATCH42_ROOT_DIRECTORY_LOOKUP.md) 已通过固定 P0 并归档三题。真实 QEMU 从根目录查到 inode 17，经 B41 读出 13 字节，见第 6、7 节。

[BATCH41 按 inode 读取普通文件](tinyos/BATCH41_DISK_FILE_READ.md) 已通过固定 P0 并归档三题。真实 QEMU 从单扇区文件交付 13 字节，见第 6、7 节。

[BATCH40 按编号定位和解码磁盘 inode](tinyos/BATCH40_DISK_INODE.md) 已通过固定 P0 并归档三题。真实 QEMU 按编号读出一条普通文件记录，见第 6、7 节。

[BATCH39 数据位图的分配与释放](tinyos/BATCH39_DATA_BITMAP.md) 已通过固定 P0 并归档三题。宿主验证有效位边界，隔离 QEMU 验证经块缓存写回位图，见第 6、7 节。

[BATCH38 读取超级块与校验磁盘布局](tinyos/BATCH38_SUPERBLOCK_LAYOUT.md) 已通过固定 P0 并归档三题。真实 QEMU 验证合法布局和坏魔数拒绝，见第 6、7 节。

[BATCH37 单槽块缓存与显式写回](tinyos/BATCH37_SINGLE_SLOT_BLOCK_CACHE.md) 已完成实现、固定 P0 和三题归档，见第 6、7 节。

[BATCH36 向 QEMU VirtIO 块设备写入扇区](tinyos/BATCH36_VIRTIO_BLOCK_WRITE.md) 已完成实现、固定 P0 和三题归档。临时镜像验证写入范围和只读拒绝，见第 6、7 节。

[BATCH35 从 QEMU VirtIO 块设备读取扇区](tinyos/BATCH35_VIRTIO_BLOCK_READ.md) 已通过固定 P0 并归档三题。启动探针确认两次扇区读使用同一队列、越界请求在提交前返回，以及无盘时继续启动。见第 5、7 节。

[BATCH34 shell 的标准输入重定向](tinyos/BATCH34_INPUT_REDIRECTION.md) 已完成实现、固定 P0 和三题归档。正式 QEMU 验证 `< 路径` 只改绑子进程的 FD 0，父 shell 继续读控制台，成功和失败路径均回收。见第 7—8 节。

[BATCH33 用 dup2 将打开文件绑定到指定 FD](tinyos/BATCH33_DUP2.md) 已完成实现、固定 P0 和三题归档。真实 QEMU 验证子进程改绑 stdin 后跨 exec 继续读文件，父进程的控制台绑定保持，见第 7—8 节。

[BATCH32 shell 分词与前台命令参数](tinyos/BATCH32_SHELL_ARGUMENTS.md) 已完成实现、固定 P0 和三题归档。正式 shell 按 ASCII 空格分词，子进程通过 20 号执行，worker 输出额外参数。真实 QEMU 的十组串口输入和四次前台收集均通过，见第 8—9 节。

[BATCH31 exec 参数传递](tinyos/BATCH31_EXEC_ARGUMENTS.md) 已通过全部固定 P0 并归档三题。真实 QEMU 验证参数拒绝后旧程序继续、合法重试保持身份和 FD、旧新空间完整回收，见第 7—8 节。

[BATCH30 用户态 shell](tinyos/BATCH30_USER_SHELL.md) 已通过实现和固定 P0，三题已归档。正式 QEMU 验证前台命令经 fork、路径 exec 和精确 waitpid 后返回提示符，退出时回收页和文件引用。

最近[BATCH29：按路径执行内置程序](tinyos/BATCH29_PATH_EXEC.md)路径执行、固定P0及头文件复验通过，三题已归档，见第13—14节。
路径复制/lookup/文件记录身份→既有程序ID→原exec事务，新增19号ABI；正常user增加e→worker，经保留的stdout输出。
限定已登记两ELF，不叠加shell/argv/路径SPAWN；固定验收与原三题集中在当批。

最近[BATCH28：标准输入输出与新进程资源](tinyos/BATCH28_STANDARD_STREAMS.md)功能、全部既定P0与三题原答/集中澄清归档完成，本批收尾，见第14—16节。
user模式fresh创建全新0/1/2，三个独立Console打开对象及R/W/W权限；作者锁定SPAWN全新资源、不继承父FD。
fork继承含空洞/共享引用，exec原样保留，exit关闭；kdbg创建仍空表。137宿主/3CTest、正式user19/默认36/生命周期21项真实QEMU及旧27项回归通过，108源保持；原答与集中澄清在当批第16节。

最近[BATCH27：控制台FD与用户读写](tinyos/BATCH27_CONSOLE_FILE_DESCRIPTORS.md)功能、全部既定P0及三题原答/集中澄清归档完成，本批收尾，见第14—16节。
OpenFileKind/同池引用扩Console，/dev/console精确分派；READ16正长度暂空-2，新增FDwrite18保留旧5。
默认kdbg/user模式互斥，user只有应用在SIE0读取事务中主动poll，无后台生产者；标准流进入B28，shell仍待后续。
宿主130组/3CTest、默认36/正式user19/独立retry23项真实QEMU与旧35页回归通过，107源一致。小用户镜像6页回收与旧BSS7页空间分别核对；证据与限制在当批第15节。

最近[BATCH26：长期控制台设备与服务](tinyos/BATCH26_CONSOLE_DEVICE_SERVICE.md)功能、全部既定P0与三题原答/集中澄清归档完成，本批收尾。
ConsoleDevice持有队列/收发回调，私有服务长期拥有设备，boot一次配置，默认kdbg经统一设备收发；当前仍A独占。
本批先明确设备寿命/硬件适配，不叠加FD种类/用户ABI/标准流；未来多执行者输入须另设串行化。
宿主120组/真实默认QEMU36项、一次配置/静态owner和真实收发链、零运行PMM及独立35页进程回归通过，106源保持；完整证据与限制在当批第10—11节。

最近[BATCH25：控制台原始输入队列](tinyos/BATCH25_CONSOLE_INPUT_QUEUE.md)功能、全部既定P0与三题原答/集中澄清归档完成，本批收尾。
固定256字节环拆分查看/消费，task_a唯一生产者和消费者；先判容量再读UART，feed完成后提交。
不新增用户ABI/标准FD/IRQ或全局输入服务，未来输入服务另定生命周期与消费归属。
宿主115组、真实控制台27项/55字节push-peek-feed-commit、默认安静/PMM保持及独立35页旧进程回归通过；102正式源稳定，证据与限制在当批第11节。

2026-11-01作者亲写的C++最小静态对象运行时已通过正式构建/75个宿主组/正常QEMU，以及临时真实QEMU的两全局对象构造、二次init拒绝、局部析构、DSO筛选、全局逆序/重复finalize与entry受控返回验证。机制、证据和支持限制集中在[标准库与运行时主题](CPP_STANDARD_LIBRARY.md#当前插入试验静态对象生命周期2026-10-31)。随后已恢复并实现BATCH08；不将最小运行时成功等同于完整C++库、堆、异常或并发支持。

[BATCH06：多页数据/BSS 与有界用户页集合](tinyos/BATCH06_MULTI_PAGE_DATA.md)功能、P0验证及理解题归档均已完成。UserMemory改为有界页集合，数据/BSS可跨页，代码/栈仍各一页，共享root与静态调度保持。上一批[BATCH05](tinyos/BATCH05_ELF_LOADER.md)的布局配置和公开C入口继续使用。

BATCH06验证包括：完整构建无警告、70个具体宿主场景通过、默认跨页BSS运行及6页退出回收、重叠/容量零分配拒绝、分隔PA的跨页文件/BSS复制、第四flush失败完整回滚及第二数据页free失败重试。详情与证据只在BATCH06维护。

最近[BATCH07：安全写回用户内存](tinyos/BATCH07_COPY_TO_USER.md)功能、P0与三题归档均已完成。作者实现逐页V/R/W/U写回及GET_TIME接线，协作者补齐简化后的两次栈采样演示和必要验证：完整构建无警告、75个具体宿主场景、正式QEMU及临时3+5跨页/代码拒绝/六页回收均通过。三题集中澄清const页表与内容、失败返回-1和合法前缀、原始time/睡眠次数/字节数，以及已有映射为何无需分配或TLB刷新。证据和原答/修正版留在当批文档。

最近[BATCH08：独立用户根页表与显式地址空间生命周期](tinyos/BATCH08_PRIVATE_ADDRESS_SPACE.md)功能、全部P0及三题集中审查归档已完成。UserAddressSpace拥有私有root、借用内核根，内部保留UserMemory；82组宿主及真实QEMU验证同VA不同PA隔离、跨槽零分配拒绝、S/U/idle选根、用户timer、syscall私有root和退出7页恢复。三题集中澄清并列根分支、共享映射、活动根销毁及root-only重试。保持单用户正式演示、静态任务、单hart/ASID0，无fork/exec或堆；完整证据与限制只在当批维护。

最近[BATCH09：双用户任务与同址数据隔离](tinyos/BATCH09_TWO_USER_TASKS.md)功能、全部既定P0及三题集中审查归档完成。保留两S，同一ELF装入两份私有空间，初始a0传tag0/1，双U三轮保持同VA私有计数；82组宿主、真实双U切根/syscall/用户timer、首退7页且幸存者保持、再退7页和启动拒绝8页清理均通过。三题澄清0/1下标、a0传递与完整外层7页释放；完整证据与限制见当批。

最近[BATCH10：用户退出码与异常终止原因](tinyos/BATCH10_USER_EXIT_RESULT.md)功能、全部既定P0及三题集中审查归档完成。默认双0、main返回23、真实FAULT13与完整负long、初始化/分配清旧结果、无效入口零修改及7+7释放/结果保留均通过；82宿主及正式构建/双U日志通过。三题澄清用户ABI返回、reason区分与task_destroy保留结果；当批尚无wait/fork或槽复用，完整证据只见当批；当前复用进展见下一行BATCH11。

最近[BATCH11：收集用户退出结果与静态槽复用](tinyos/BATCH11_REAP_AND_REUSE.md)Process/REAP与槽复用功能验证通过：82宿主、正式双U收集、21次事务边界调用、同槽新ID4真实执行及FAULT/完整负long收集、7+7回收均通过。保持两S两U与单hart安全boot/trap阶段。sched_init全Process预检/全槽重置及原子拒绝、idle现场专项验证也通过；三题原答/集中审查/修正版已归档，本批收尾。

最近[BATCH12：用户请求创建内置镜像任务](tinyos/BATCH12_BUILTIN_SPAWN.md)功能、全部既定P0、执行路径梳理和原三题原答/集中审查均归档，本批收尾。完整构建/82宿主/实际SPAWN与收集、回滚/重试、现场/隔离/回收/8KiB栈观测通过；保持单hart固定槽，不扩展fork/exec或VFS。

最近[BATCH13：复制当前用户空间与执行现场的FORK](tinyos/BATCH13_EAGER_FORK.md)功能、全部既定P0及三题原答/集中审查已归档，本批收尾。正式父5/子0、运行快照/权限/页隔离/子31收集、槽满与L0分配失败回滚/重试、28次合法释放及8KiB栈观测通过；完整证据与限制只在本批维护。

最近[BATCH14：保持任务身份并替换内置用户镜像](tinyos/BATCH14_BUILTIN_EXEC.md)功能、全部既定P0与原三题原答/集中审查已归档，本批收尾。同Task/ID5替换空间与fresh frame，tag3退出37并由父按原ID收集；一次准备失败保留旧程序且实际重试成功，35次合法释放/8KiB栈观测通过，完整证据只在本批维护。

最近[BATCH15：父子关系、等待收集与孤儿收养](tinyos/BATCH15_PARENT_AND_WAIT.md)功能、全部既定P0、路径梳理及原三题原答/集中审查/修正版均归档，本批收尾。
Process记录父公开ID，boot登记U1/ID3为收养者，SPAWN/FORK设置父、EXEC保持；限父REAP与WAITPID11支持任意孩子，父退出转交活/DEAD孩子。五槽、真实非父拒绝/坏地址重试、孤儿转交与35次合法页面释放均验证通过；详细证据只在当批维护。

最近[BATCH16：提取固定任务表](tinyos/BATCH16_TASK_TABLE.md)功能/全部P0、追加500轮压力、路径梳理及三题原答/集中审查/修正版均已归档，本批收尾。
Task/同槽Process存储、ID/高水位与分配回收归TaskTable，调度与用户操作保持；宿主2500记录及真实QEMU2000子进程压力、原主线/35页回收、五槽孤儿及ID耗尽边界均通过。

最近[BATCH17：分离用户任务操作](tinyos/BATCH17_USER_TASK_OPERATIONS.md)功能/全部P0及三题原答/集中审查/修正版均归档，本批收尾。
用户创建/fork、exec、退出分别落在三个实现文件，显式依赖与原C接口保持；原正常35页资源链、500轮压力、活孤儿及EXEC准备失败/真实重试通过，不改变内置镜像配置。

TinyOS当前已具备独立用户根、分页多任务、运行期SPAWN、立即复制FORK、内置镜像EXEC、限父等待收集与固定根孤儿收养；阻塞等待与路径式execve尚未实现。不能按TinyOS批次编号或单个syscall直接换算rCore章节。

最近[BATCH18：不同内置ELF选择](tinyos/BATCH18_BUILTIN_PROGRAMS.md)功能/全部既定P0及三题原答/集中澄清/修正版均完成，本批收尾。
DEMO0/WORKER1独立ELF，一次性镜像表与准备模块，新12/13分离镜像编号/入口参数，旧8/10保持默认DEMO；
完整/增量构建、嵌入字节、registry13项、新编号0参数0、正常35页资源链、指定WORKER准备OOM/实际继续重试与原宿主/500轮压力均通过。详情和验证限制集中在当批。

最近[BATCH19：只读内置文件与按偏移读取](tinyos/BATCH19_BUILTIN_FILE_SYSTEM.md)功能、全部既定P0及三题归档完成，本批收尾。
以完整文件名查找永久只读字节，提供无隐式位置的read_at；boot实际读取两个ELF magic和18字节about，从lookup结果取得原镜像输入。
宿主7组及原回归、500轮压力、最终正常QEMU的文件来源/零PMM及35页资源链均通过；用户FD、路径执行入口、目录与磁盘后端继续分批推进。

最近[BATCH20：用户按路径读取](tinyos/BATCH20_USER_FILE_READ.md)功能/全部既定P0及三题已归档，本批收尾。
新增显式offset的READ_FILE14，用户路径复制→文件查找/读取→安全拷出；文件服务借用boot私有长期FS，不添加FD/游标或Process状态。
宿主三组及原suite、32次真实U边界、最终正常四次7/11和原35页资源链通过；下一批再设计打开文件状态。

最近[BATCH21：打开文件对象与FD表](tinyos/BATCH21_OPEN_FILE_MODEL.md)功能/全部既定P0与三题归档完成，本批收尾。
先做内核有界打开对象/引用/FD关系、独立与共享位置、boot短演示；下一批再接Process与用户open/read/close。

最近[BATCH22：进程FD与用户open/read/close](tinyos/BATCH22_PROCESS_FILE_DESCRIPTORS.md)功能、全部既定P0与原三题集中澄清归档完成，本批收尾。
独立文件服务拥有系统打开池，Process拥有FD表；新15/16/17与fork共享/exec保留/退出关闭，原READ_FILE14保持。
宿主104/正常QEMU34项、33次真实文件边界与共享FD生命周期通过；35页正常与56页生命周期账本、最终池空保持，详细证据与fixture限制集中在当批第18节。

最近[BATCH23：UART轮询接收与内核回显](tinyos/BATCH23_UART_POLLING_INPUT.md)功能、全部既定P0及三题集中澄清归档完成，本批收尾。
作者选择先补输入驱动：uart_try_getchar返回原始字节或-1，task_a唯一接收并回显，复用现槽替换A刷屏；后续再分批接用户控制台/标准流、路径执行与最小shell，不在本批加临时ABI/PLIC/队列。
作者另提出UART接通后先增加小型内核文件查看工具（cat/hex），直接复用已有lookup/read_at方便调试；另批设计命令层，不扩B23固定P0，也不替代未来U-mode shell。
实际5字节z/NUL/ff/CR/LF逐个接收/回显、前后空及定时抢占与原35页资源链保持，整合QEMU41项/宿主104通过；具体证据与旧五页测试适配限制见当批第8节。

最近[BATCH24：内核cat/hex文件查看](tinyos/BATCH24_KERNEL_FILE_CONSOLE.md)功能、全部既定P0及三题集中澄清归档完成，本批收尾。
console管有界ASCII行/编辑/分派并lookup，file_view只读BuiltinFile按局部offset输出原字节或64字节hex；task_a局部C++迁移并栈上持对象、显式传UART writer，无全局console/新FD/用户ABI。接口与C符号准备通过，完整P0留实现后。
作者2026-11-16要求回归从普通启动移到test：默认仅A且过程trace0（中断/调度保留），原用户负载和boot自测由make test-process隔离运行；27项/35页账本及压力入口2轮适配通过。B24第12节保留证据与待修项，不把短命令通过当整批完成。
后续行状态已修，宿主110用例/实际五命令QEMU20项/最新独立35页进程回归全过，100源一致；安静交互、PMM/文件池保持与后续定时抢占均实证，最终证据与限制见第13节。残留未用声明仅清理建议，不增加功能门槛。

rCore 第一至第四章的独立学习批次已经收尾。当前在 TinyOS 主线上借鉴后续章节，范围见 [第一版的完成范围](#第一版的完成范围)。

## 已完成批次

编号属于 TinyOS 改造线，与 rCore 的 BATCH 编号分别维护。

| 批次 | 主题 | 结果 |
| --- | --- | --- |
| [BATCH01](tinyos/BATCH01_CPP_MODULE.md) | C++ 段复制模块接入 | 真实目标混合编译、C ABI、复制和补零通过 |
| [BATCH02](tinyos/BATCH02_PMM.md) | 物理页分配器封装 | 单一状态、LIFO 回收、清零、不可复制约束通过 |
| [BATCH03](tinyos/BATCH03_ADDRESS_PAGE_TABLE.md) | 地址、页号、PTE 与页表 | 类型检查和页表操作接入，原编解码及布局契约保持 |
| [BATCH04](tinyos/BATCH04_USER_MEMORY.md) | 用户内存准备、访问与释放 | 类型化复制、释放重试、循环化及 C 接口兼容通过 |
| [BATCH05](tinyos/BATCH05_ELF_LOADER.md) | ELF 装载模块与布局配置 | 策略与机制分开，启动接线及配置验证通过 |
| [BATCH06](tinyos/BATCH06_MULTI_PAGE_DATA.md) | 多页数据/BSS与有界页集合 | 功能、P0与三题原答/审查/修正版归档完成 |
| [BATCH07](tinyos/BATCH07_COPY_TO_USER.md) | 安全写回用户内存与GET_TIME | 功能、P0与三题原答/审查/修正版归档完成 |
| [BATCH08](tinyos/BATCH08_PRIVATE_ADDRESS_SPACE.md) | 独立用户root与显式生命周期 | 功能/P0及三题原答/集中审查/修正版归档完成 |
| [BATCH09](tinyos/BATCH09_TWO_USER_TASKS.md) | 双用户任务与同址数据隔离 | 功能/P0及三题原答/集中审查/修正版归档完成 |
| [BATCH10](tinyos/BATCH10_USER_EXIT_RESULT.md) | 用户退出码与异常终止原因 | 功能/P0及三题原答/集中审查/修正版归档完成 |
| [BATCH11](tinyos/BATCH11_REAP_AND_REUSE.md) | Process、退出结果收集与静态槽复用 | 功能/P0及三题原答/集中审查/修正版归档完成 |
| [BATCH12](tinyos/BATCH12_BUILTIN_SPAWN.md) | 用户请求创建内置ELF任务 | 功能/P0及三题原答/集中审查/修正版归档完成 |
| [BATCH13](tinyos/BATCH13_EAGER_FORK.md) | 立即复制用户空间与执行现场的FORK | 功能/P0及三题原答/集中审查/修正版归档完成 |
| [BATCH14](tinyos/BATCH14_BUILTIN_EXEC.md) | 同Task替换内置用户镜像的EXEC | 功能/P0及三题原答/集中审查归档完成 |
| [BATCH15](tinyos/BATCH15_PARENT_AND_WAIT.md) | 父子权限、WAITPID与固定根孤儿收养 | 功能/P0及三题原答/集中审查归档完成 |
| [BATCH16](tinyos/BATCH16_TASK_TABLE.md) | 固定任务表与稳定槽存储 | 功能/P0/500轮压力及三题原答/集中审查归档完成 |
| [BATCH17](tinyos/BATCH17_USER_TASK_OPERATIONS.md) | 用户任务资源事务分离 | 功能/P0及三题原答/集中审查归档完成 |
| [BATCH18](tinyos/BATCH18_BUILTIN_PROGRAMS.md) | 不同内置ELF选择与EXEC | 功能/P0及三题原答/集中审查归档完成 |

日常入口见 [批次索引](tinyos/README.md)。此前受限 ELF 功能本身的学习记录见 [ELF 学习总结](USER_ELF_LEARNING.md)；其历史任务留在 [USER_ELF_LOADING.md](USER_ELF_LOADING.md)。

标准库基础支持有独立主题文档 [CPP_STANDARD_LIBRARY.md](CPP_STANDARD_LIBRARY.md)，不把它误记为完整 STL 或完整 C++ 运行时已经接入。

## 当前模块边界

| 模块 | 负责什么 | 当前边界 |
| --- | --- | --- |
| boot | 选择镜像和演示布局、启动任务 | 布局策略留在启动侧 |
| user_loader | 校验、分配、复制、映射、刷新和失败清理 | 两个LOAD，代码/栈各一页，数据最多14页，完整范围限制用户根槽1 |
| UserAddressSpace | 私有根归属、模板借用、资源状态和外层销毁 | 借用槽0/2、私有槽1，活动根拒绝释放，根free失败可重试 |
| UserMemory | 记录页归属并显式释放 | 借用root，最多16条内容页记录，支持部分释放重试 |
| user_access | 按用户映射和权限复制数据 | 读取逐页V/R/U，写回逐页V/R/W/U，后页失败可留下合法前缀；不改映射或归属 |
| Process与创建服务 | 空间/退出记录拥有关系，内置ELF创建和运行快照复制 | Process不持有Task栈或第二套PID；SPAWN/FORK最后转移空间并发布Task，部分复制失败保持归属待清理 |
| task/scheduler | 固定槽/公开ID、调度状态/现场、终止与收集编排 | 五槽静态8KiB内核栈，可运行期创建与复用，限父收集与根收养；进程内部页操作交给Process/MM |
| fs | 查找或打开文件、管理 FD 与打开对象、执行文件 I/O | 调度侧统一校验调用者，文件系统分发 FD 操作。读数据成功复制给用户后，才推进文件偏移或消费流数据 |
| Sv39PageTable 与地址/PTE 类型 | 构表、查询、解除映射和空表回收 | 4 KiB 叶；表页仍为 512 个原始条目 |
| PMM | 分配、清零和归还物理页 | 单 hart、固定可分配区间 |
| RISC-V 架构层 | satp、TLB、trap 等硬件操作 | 与可在宿主验证的软件构表分开 |

MMU 是 CPU 硬件。软件内存子系统按分配器、页表、用户内存和架构操作划分职责，不把所有状态集中到一个庞大的 MMU 类中。

## 仍然有效的限制

- 正式演示由boot创建两个用户任务，U1依次SPAWN/wait与FORK/EXEC/wait；各有私有root、借用共同内核分支。五槽静态池，正式主线使用四槽。
- ELF装载保留受限两段，代码/栈各一页，数据/BSS最多14页；布局配置不执行ELF重定位，没有堆或动态区域。
- 页表物理地址的直接访问依赖现有恒等映射；仅有单 hart 的本地 TLB 刷新。
- UserMemory 的显式释放支持部分失败后重试。prepare/loader 的回滚自身再失败时，仍有历史局部资源归属限制，不能宣称任意故障都能完全回滚。
- PMM 仍以内核末尾和 DTB 地址保守划界，未解析 DTB 的实际 RAM 节点；没有多核锁。
- 调度器仍使用静态任务槽和8KiB内核栈；运行期创建、退出、限父收集与复用已具备，没有动态分配Task/内核栈或阻塞wait。
- C++已有自写基础头和通过验证的最小全局构造/受控终止运行时；仍不等于完整STL、堆、异常、TLS或并发支持。
- 旧 QEMU 注入脚本可能还引用旧路径、函数签名或页数。按当批需要适配，不将完整历史矩阵自动列为推进前提。
- 独立语言实验仍在 [experiments/cpp-rust](../experiments/cpp-rust/README.md)；其旧构建路径复用前需重新核对。

## 后续方向

### rCore 第 6 章存储后端

TinyOS 已能从内置文件系统和只读磁盘向用户态交付普通文件。存储后端从按编号访问磁盘扇区开始，
逐步接上 inode、目录项和用户 FD。

1. 定义块读接口，先让 TinyOS 在 QEMU 中从一张测试磁盘镜像读出已知扇区，并校验返回的字节。已在 [BATCH35](tinyos/BATCH35_VIRTIO_BLOCK_READ.md) 完成。
2. [BATCH36](tinyos/BATCH36_VIRTIO_BLOCK_WRITE.md) 已完成单扇区写入与读回。[BATCH37](tinyos/BATCH37_SINGLE_SLOT_BLOCK_CACHE.md) 已完成单槽块缓存、显式写回和换槽失败时的数据保留。
3. 定义磁盘布局。[BATCH38](tinyos/BATCH38_SUPERBLOCK_LAYOUT.md) 已完成超级块与区域边界，[BATCH39](tinyos/BATCH39_DATA_BITMAP.md) 已完成单扇区数据位图的分配与释放。[BATCH40](tinyos/BATCH40_DISK_INODE.md) 定位并解码磁盘 inode。
4. [BATCH41](tinyos/BATCH41_DISK_FILE_READ.md) 已实现按 inode 和文件偏移读取单扇区普通文件。
5. [BATCH42](tinyos/BATCH42_ROOT_DIRECTORY_LOOKUP.md) 已实现根目录项查找，让文件名关联到磁盘 inode。rCore 第 6 章的基础实现使用单层根目录，
   多级子目录可以在根目录查找验证后单独扩展。
6. [BATCH43](tinyos/BATCH43_INITIALIZE_DISK_INODE.md) 已将预留的空文件 inode 写入磁盘并重启读回。
   [BATCH44](tinyos/BATCH44_INODE_BITMAP.md) 提供运行时编号分配。
   [BATCH45](tinyos/BATCH45_CREATE_EMPTY_ROOT_FILE.md) 串起初始化和根目录命名。
   [BATCH46](tinyos/BATCH46_WRITE_EMPTY_DISK_FILE.md) 验证首次写入单扇区内容及重启后按名读回。
   [BATCH47](tinyos/BATCH47_READ_ONLY_DISK_FD.md) 开始把磁盘普通文件接入现有 FD 接口，先打通只读路径。
   [BATCH48](tinyos/BATCH48_SHELL_DISK_INPUT.md) 将只读挂盘接入正式引导，通过已有 shell 重定向读回文件。
   [BATCH49](tinyos/BATCH49_USER_DISK_WRITE.md) 将创建与首次写入接到用户 FD，实测重启后可读回。
7. [BATCH50](tinyos/BATCH50_CROSS_SECTOR_FILE_READ.md) 扩展普通文件读取，为从磁盘加载用户 ELF 准备跨扇区读取能力。
8. [BATCH51](tinyos/BATCH51_EXEC_DISK_ELF.md) 将磁盘上的用户 ELF 接入现有 exec，正式 shell 的执行、重定向与截断 ELF 拒绝已在 QEMU 验证。

[rCore 文件与目录接口](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/1fs-interface.html)、
[rCore easy-fs](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/2fs-implementation.html)、
[rCore 块设备与内核接入](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter6/3using-easy-fs-in-kernel.html)。

### rCore 第 7 章进程间通信与 I/O 重定向

TinyOS 已有标准 FD、命令行参数、`dup2` 和 `<` 输入重定向。BATCH53 完成内存字节流验收，BATCH54 完成两端 FD 的宿主与 QEMU 验收，BATCH58 已完成 shell 单管道接线及收集。 [BATCH53 固定 P0](tinyos/BATCH53_PIPE_BUFFER.md#固定-p0-通过2026-11-29) · [BATCH54 固定 P0](tinyos/BATCH54_PIPE_FDS.md#固定-p0-通过2026-11-30) · [TinyOS 第七章导读](tinyos/PIPE_PRIMER.md) · [rCore 管道](https://rcore-os.cn/rCore-Tutorial-Book-v3/chapter7/2pipe.html)

2026-11-29，作者调整下一版对象模型，采用局部 `Bind`，明确进程、执行实体、资源的职责，按具体验证路径渐进迁移。首个样本是现有的同步 FD 读。 [对象模型与迁移路线](tinyos/OBJECT_MODEL_MIGRATION.md)

### 前期进程与文件接口记录

BATCH11至BATCH21均已完成实现、既定P0与三题收尾；只读内置文件已接入原启动装载路径及用户显式偏移读取，内核打开文件模型已验证。

2026-11-11作者在B15收尾后提出现在开始拆sched，调整11月9日“多内置ELF后再拆”的顺序。
本阶段安排如下；核心仍由作者实现，协作者集中审查并承担既定P0：

1. BATCH15父子关系、限父收集、wait-any与孤儿收养已完成。
2. BATCH16提取TaskTable，BATCH17分离用户任务操作，均已完成。
3. BATCH18不同内置ELF的选择与EXEC已完成，程序替换可选择两份独立镜像，旧ABI保持。
4. BATCH19只读内置文件/查找/read_at已接回启动数据源并收尾；之后分批补路径入口、打开文件状态和磁盘后端。阻塞wait队列、COW、多线程与动态内核栈不是前置。
5. BATCH20用户按路径显式偏移读取已完成。open/read/close状态与路径EXEC分别后续安排。
6. BATCH21内核模型/启动接线及全部P0、三题已收尾；B22再集成Process/用户FD接口及fork/exec/exit生命周期，不在一批同时推进。
7. BATCH22进程FD接口及fork/exec/exit生命周期功能、全部既定P0与三题归档已收尾；路径EXEC及后端继续后续独立安排。
8. BATCH23 UART原始字节接收与内核任务回显功能、全部既定P0及三题归档已收尾；之后先另批做内核cat/hex小工具，用户console与标准流、路径EXEC和shell仍后续分别安排。
9. BATCH24内核help/cat/hex与有限行编辑功能、全部既定P0及三题归档已收尾；不引入ls/通用shell或改变用户文件位置，之后再分别推进用户控制台和路径执行。

此顺序以TinyOS当前进程管理能力为范围，不等于逐项复刻rCore第五章所有应用或练习。
以下更远方向仍是建议，不同时开工：

| 方向 | 需要先决定的内容 |
| --- | --- |
| 用户地址空间与区域归属 | 支持的区域数量、页归属、显式转移和释放失败重试 |
| 扩展 ELF 布局 | 多页段、权限、区间与边界策略；不要把配置变化当作重定位 |
| 更多独立用户程序 | B09之后再决定不同ELF、更多用户及进程管理范围 |
| 任务与调度的 C++ 组织 | 静态/动态任务边界、状态迁移、栈和现场布局 |
| 物理内存布局完善 | DTB 内存节点解析、保留区与分配范围 |

这些方向不同时开工。完整功能及有学习价值的测试由作者主导，协作者负责解释、集中审查与例行复验。

远期资料发布意向（2026-10-30）：等项目达到约相当于rCore第八章的阶段，再考虑借用GitHub搭建文档网站，整理学习/实现过程、设计取舍与注意点。当前先持续积累批次记录和验证材料，网站方案与发布范围到时再定；此意向不启动搭站或改变现有学习路线。

## 跨语言与资源约定

- C/汇编调用入口保留明确的 C ABI；C++ 类型、模板和成员声明放在 C 链接块外。
- C 与 C++ 分别编译，ISA、ABI、代码模型和链接选项统一；禁止异常或 RTTI 不等于自动具备完整运行时。
- 静态实例使用明确初始化，不引入依赖尚未实现的启动/退出运行时。
- 外部输入显式检查；普通原始地址构造和指针转换不执行地址翻译。
- 资源归属及转移必须清楚，释放失败保留剩余资源信息；不以析构吞错误或提前清空描述。
- 实现需要维护硬件或 C/汇编布局时，继续用静态断言核对。

## 每批文档怎么维护

新批次使用 `docs_from_riscv/tinyos/BATCHnn_TOPIC.md`。在同一份文件中维护：

1. 目标、范围、接口和核心不变量。
2. 实现选择、审查问题与最终修正。
3. 已验证结果、证据目录和已知限制。
4. 功能梳理、理解题原答、审查与修正版。

原任务与历史错误应标明时点，避免旧“待修”覆盖最新验收结果。完成一批后只更新索引和本文件的状态摘要；过程细节继续写入所属批次，不重新堆回总路线图。

## 历史基线

2026-10-22：TinyOS 构建及 61 个具体宿主场景通过（另有汇总 PASS），但 QEMU 在启用 Sv39 后仍停在 ELF 准备失败；当时独立 C++/Rust 实验只完成宿主验证。该阶段问题后来已修复，证据见仓库根 `.cache/code-audit/2026-10-22/`，不能用这段历史描述当前运行状态。

官方工具链参考沿用原记录：[GCC freestanding](https://gcc.gnu.org/onlinedocs/gcc/Standards.html)、[GCC C++ 选项](https://gcc.gnu.org/onlinedocs/gcc/C_002b_002b-Dialect-Options.html)。
