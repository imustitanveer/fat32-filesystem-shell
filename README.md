# FAT32 Filesystem Shell (C)
A user-space shell utility that interprets and manipulates a FAT32 filesystem image.  
Built in C as part of an Operating Systems project.
---
## 🚀 Features
- FAT32 boot sector parsing (BPB)
- Directory navigation:
  - `ls`
  - `cd`
  - `pwd`
- File operations:
  - `open`, `close`, `lsof`
  - `lseek`, `read`
- File creation:
  - `creat`
- Directory creation:
  - `mkdir` (with `.` and `..` initialization)
- Deletion:
  - `rm`
  - `rmdir`
- Rename:
  - `mv` (within same directory)
- Dynamic directory expansion (multi-cluster directories)
- Accurate FAT32 cluster traversal and chaining
---
## 🧠 Concepts Implemented
- FAT32 File Allocation Table traversal
- Cluster-to-byte offset calculation
- Multi-cluster file reading
- Directory entry parsing (32-byte entries)
- Safe filesystem mutation:
  - FAT updates
  - Cluster allocation & freeing
- Byte-accurate file reads (no over-read beyond EOF)
---
## 🛠️ Build Instructions
```bash
make
```

---

▶️ Run
```bash
./bin/filesys fat32.img
```
---

💻 Example Usage
```bash
info
ls
cd BLUE
ls
cd ..
creat TEST
mkdir NEWDIR
open TEST -r
read TEST 10
rm TEST
rmdir NEWDIR
mv OLD NEW
pwd
exit
```
---

📌 Supported Commands
```bash
info
ls
cd
pwd
open
close
lsof
lseek
read
creat
mkdir
rm
rmdir
mv
exit
```
---

⚠️ Assumptions

* Only short (8.3) filenames are supported
* No deep path parsing (commands operate in current directory)
* Maximum 10 open files at a time
* mv supports rename within the same directory only
* write does not extend file size (safe limited implementation)

---

⚠️ Known Limitations

* No long filename (LFN) support
* No cross-directory mv
* write does not allocate new clusters
* No timestamps stored in directory entries

---

🧪 Testing

Tested with:

* Multi-cluster file reads
* Directory expansion beyond single cluster
* File creation and deletion
* Nested directory operations
* Persistence across runs

---

🏁 Project Structure
```bash
filesys/
├── src/
├── include/
├── Makefile
├── README.md
```
---

👤 Author

Musti Tanvir