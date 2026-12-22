MiniShell — A Lightweight Unix Shell in C
A lightweight, interactive command-line shell built from scratch in C using POSIX system calls. MiniShell demonstrates how an operating-system shell works internally: it reads user commands, parses them, creates processes, connects commands through pipes, redirects input and output, and manages foreground and background jobs.

This project was developed as an Operating Systems implementation project to explore process creation, process control, file descriptors, inter-process communication (IPC), and signal handling.
Overview
MiniShell provides a simple terminal environment where users can execute system commands and combine them using familiar shell operators. It uses core POSIX mechanisms such as fork(), execvp(), waitpid(), pipe(), dup2(), open(), process groups, and signals.

The goal is not to recreate every feature of Bash. Instead, the project focuses on implementing the fundamental mechanisms behind a Unix-like shell in a compact and understandable C program.
Features
- Command execution — Runs external programs using fork() and execvp().
- Command parsing — Tokenizes commands and recognizes shell operators, quoted arguments, and escaped characters.
- Input redirection (<) — Reads command input from a file.
- Output redirection (>) — Writes command output to a file, replacing its previous contents.
- Append redirection (>>) — Adds command output to the end of a file.
- Pipelines (|) — Connects multiple commands so the output of one command becomes the input of the next.
- Background execution (&) — Starts a command or pipeline without blocking the shell prompt.
- Job management (jobs) — Displays tracked background and stopped jobs.
- Foreground and background control (fg, bg) — Resumes a stopped job in the foreground or background.
- Built-in commands — Supports cd, exit, jobs, fg, and bg.
- Signal handling — Supports terminal job control, including Ctrl+C to interrupt a foreground process and Ctrl+Z to suspend it.
- Home-directory navigation — Supports cd, cd ~, and paths beginning with ~/.
Technologies
Technology	Purpose
C	Core implementation
POSIX system calls	Process creation, execution, pipes, file handling, and waiting
Linux / Unix-like terminal	Build and run environment
GCC	Compilation
Project Structure
MiniShell/
└── myshell_final.c    # Complete shell implementation
The project is intentionally kept in a single C source file to make the implementation easy to build, run, and study.
Requirements
- Linux or another POSIX-compatible operating system
- GCC or a compatible C compiler
- A terminal
Note: The project uses POSIX process and terminal-control APIs. It is designed for a Unix-like environment and is not intended to compile natively as a Windows command-line program.

Installation and Setup
1. Clone the repository

2. Compile the program
gcc -Wall -Wextra -Wpedantic -std=c11 myshell_final.c -o myshell
The command compiles the source code and creates an executable named myshell.
3. Run MiniShell
./myshell
You should see a prompt similar to:
myshell:/home/user$
You can now enter commands.

To leave MiniShell, run:
exit
Usage and Examples
1. Execute basic commands
Run standard system commands just as you would in a terminal:
pwd
ls
ls -l
whoami
date
2. Change directories
cd /tmp
pwd

cd ~
pwd
Running cd without an argument takes you to the home directory.
3. Input redirection (<)
Read input from a file instead of the keyboard:
sort < names.txt
4. Output redirection (>)
Save command output to a file. Existing contents are overwritten:
ls -l > files.txt
cat files.txt
5. Append output (>>)
Append output to an existing file:
echo "First entry" > log.txt
echo "Second entry" >> log.txt
cat log.txt
6. Pipelines (|)
Connect commands together. The output of one command is passed as input to the next:
ls -l | sort
Multiple commands can be connected in one pipeline:
cat names.txt | sort | wc -l
7. Background execution (&)
Run a command in the background so the shell can immediately accept another command:
sleep 30 &
MiniShell displays a job number and process-group ID.
8. View active jobs
jobs
The job list displays tracked jobs and their states, such as Running or Stopped.
9. Suspend and resume processes
Start a long-running foreground command:
sleep 100
- Press Ctrl+C to interrupt the foreground command.
- Press Ctrl+Z to suspend the foreground command.
After suspending a command, use:
jobs
Resume a stopped job in the background:
bg %1
Resume a job in the foreground:
fg %1
Replace 1 with the job number displayed by MiniShell.
How It Works
MiniShell follows a basic shell execution cycle:
1. Read input — Displays the prompt and reads a command line from the user.
2. Tokenize input — Splits the command into tokens while handling quoted arguments, escaped characters, and operators.
3. Parse the command — Identifies commands, arguments, redirections, pipelines, and background execution.
4. Prepare execution — Creates pipes when commands need to communicate and prepares file redirections where requested.
5. Create processes — Uses fork() to create child processes.
6. Execute commands — Uses execvp() to replace child-process code with the requested program.
7. Manage processes — Uses process groups, waitpid(), and signal handling to manage foreground, background, and stopped jobs.
8. Return to the prompt — Waits for foreground work to finish or allows background work to continue.
Core system calls used
Function	Role in MiniShell
fork()	Creates child processes
execvp()	Executes external commands
waitpid()	Waits for processes and monitors job state
pipe()	Creates communication channels between processes
dup2()	Redirects standard input and output
open()	Opens files for input and output redirection
chdir()	Changes the shell's working directory
setpgid()	Places processes into process groups for job control
tcsetpgrp()	Transfers terminal control between the shell and foreground jobs
kill()	Sends signals to process groups
Concepts Demonstrated
This project provides practical implementation experience with several Operating Systems concepts:
- Process creation and execution: Creating child processes and replacing their program images.
- Parent-child process relationship: Coordinating the shell and the processes it launches.
- Inter-process communication: Passing data between commands through pipes.
- File descriptor management: Redirecting standard input and output using file descriptors.
- Process synchronization: Waiting for foreground processes and tracking process state changes.
- Process groups: Managing related processes as a single job.
- Signal handling: Responding appropriately to terminal signals such as interrupt and suspend.
- Job control: Managing foreground, background, and stopped processes.
Current Scope and Limitations
MiniShell implements a focused set of common shell features for learning and demonstration. It is not a complete replacement for Bash or other production shells.

The current implementation does not aim to support advanced shell functionality such as:
- Environment-variable expansion (for example, $HOME in general command arguments)
- Wildcard expansion (such as *.txt)
- Command substitution
- Shell scripting and control structures
- Logical operators such as && and ||
- Full Bash-compatible syntax and behavior
Commands available on the system can be executed, but their availability depends on the operating system and the user's PATH.
Learning Outcomes
By building MiniShell, the project demonstrates how a command-line shell coordinates operating-system facilities instead of simply launching programs. It connects theoretical OS topics with practical C programming and POSIX system calls.