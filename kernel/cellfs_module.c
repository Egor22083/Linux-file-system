#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/fs_context.h>
#include <linux/buffer_head.h>
#include <linux/slab.h>
#include <linux/blkdev.h>
#include <linux/statfs.h>
#include <linux/uio.h>
#include <linux/string.h>
#include <linux/time.h>

#include "../include/disk_layout.h"

static char *backing_path = "/dev/vda";
static int hdr_sector = 0;
static int mirror_sector = 5;
static int label_cap = 64;
static int chunks_each = 3;

module_param(backing_path, charp, 0444);
module_param(hdr_sector, int, 0444);
module_param(mirror_sector, int, 0444);
module_param(label_cap, int, 0444);
module_param(chunks_each, int, 0444);

MODULE_PARM_DESC(backing_path, "Block device node");
MODULE_PARM_DESC(hdr_sector, "Primary header position");
MODULE_PARM_DESC(mirror_sector, "Mirror header position");
MODULE_PARM_DESC(label_cap, "Label field capacity");
MODULE_PARM_DESC(chunks_each, "Data chunks per cell");

struct cell_volume_info {
    u32 total_cells;
    u32 reg_base;
    u32 dat_base;
    u64 dev_cap;
};

struct cell_handle {
    u32 cell_id;
    u32 phys_chunks[CELLFS_CHUNK_LIMIT];
};

#define CVINFO(s)   ((struct cell_volume_info *)((s)->s_fs_info))
#define CHANDLE(i)  ((struct cell_handle *)((i)->i_private))

static int decode_cell_name(const struct qstr *nm)
{
    const char *raw = nm->name;
    char digits[CELLFS_DIGITS + 1];
    unsigned long num;
    int i;

    if (nm->len != CELLFS_NAME_TOTAL)
        return -1;
    if (raw[0] != 'r' || raw[1] != 'e' || raw[2] != 'c' || raw[3] != '_')
        return -1;
    for (i = 0; i < CELLFS_DIGITS; i++) {
        if (raw[CELLFS_TAG_SZ + i] < '0' || raw[CELLFS_TAG_SZ + i] > '9')
            return -1;
        digits[i] = raw[CELLFS_TAG_SZ + i];
    }
    digits[CELLFS_DIGITS] = '\0';
    if (kstrtoul(digits, 10, &num))
        return -1;
    return (int)num;
}

static void encode_cell_name(int id, char *dst)
{
    snprintf(dst, CELLFS_NAME_TOTAL + 1, "rec_%06d", id);
}

static int fetch_entry(struct super_block *sb, int id, struct cellfs_entry *out)
{
    struct cell_volume_info *vi = CVINFO(sb);
    struct buffer_head *bh;

    bh = sb_bread(sb, vi->reg_base + id);
    if (!bh)
        return -EIO;
    memcpy(out, bh->b_data, sizeof(*out));
    brelse(bh);
    return 0;
}

static int commit_entry(struct super_block *sb, int id,
                        const struct cellfs_entry *data)
{
    struct cell_volume_info *vi = CVINFO(sb);
    struct buffer_head *bh;

    bh = sb_bread(sb, vi->reg_base + id);
    if (!bh)
        return -EIO;
    memcpy(bh->b_data, data, sizeof(*data));
    mark_buffer_dirty(bh);
    sync_dirty_buffer(bh);
    brelse(bh);
    return 0;
}

static ssize_t cell_read_iter(struct kiocb *req, struct iov_iter *sink)
{
    struct inode *node = file_inode(req->ki_filp);
    struct cell_handle *ch = CHANDLE(node);
    struct super_block *sb = node->i_sb;
    loff_t pos = req->ki_pos;
    size_t want = iov_iter_count(sink);
    ssize_t done = 0;

    if (pos >= node->i_size)
        return 0;
    if (pos + want > node->i_size)
        want = node->i_size - pos;

    while (want > 0) {
        unsigned chunk_idx = pos / CELLFS_SECTOR;
        unsigned inner_off = pos % CELLFS_SECTOR;
        size_t fragment = want;
        struct buffer_head *bh;

        if (fragment > CELLFS_SECTOR - inner_off)
            fragment = CELLFS_SECTOR - inner_off;
        if (chunk_idx >= (unsigned)chunks_each)
            break;

        bh = sb_bread(sb, ch->phys_chunks[chunk_idx]);
        if (!bh)
            return done > 0 ? done : -EIO;

        if (copy_to_iter(bh->b_data + inner_off, fragment, sink) != fragment) {
            brelse(bh);
            return done > 0 ? done : -EFAULT;
        }
        brelse(bh);

        pos += fragment;
        want -= fragment;
        done += fragment;
    }
    req->ki_pos = pos;
    return done;
}

static ssize_t cell_write_iter(struct kiocb *req, struct iov_iter *source)
{
    struct inode *node = file_inode(req->ki_filp);
    struct cell_handle *ch = CHANDLE(node);
    struct super_block *sb = node->i_sb;
    loff_t pos = req->ki_pos;
    size_t want = iov_iter_count(source);
    ssize_t done = 0;
    loff_t ceiling = (loff_t)chunks_each * CELLFS_SECTOR;

    if (pos >= ceiling)
        return -ENOSPC;
    if (pos + want > ceiling)
        want = ceiling - pos;

    while (want > 0) {
        unsigned chunk_idx = pos / CELLFS_SECTOR;
        unsigned inner_off = pos % CELLFS_SECTOR;
        size_t fragment = want;
        struct buffer_head *bh;

        if (fragment > CELLFS_SECTOR - inner_off)
            fragment = CELLFS_SECTOR - inner_off;
        if (chunk_idx >= (unsigned)chunks_each)
            break;

        bh = sb_bread(sb, ch->phys_chunks[chunk_idx]);
        if (!bh)
            return done > 0 ? done : -EIO;

        if (copy_from_iter(bh->b_data + inner_off, fragment, source) != fragment) {
            brelse(bh);
            return done > 0 ? done : -EFAULT;
        }
        mark_buffer_dirty(bh);
        sync_dirty_buffer(bh);
        brelse(bh);

        pos += fragment;
        want -= fragment;
        done += fragment;
    }
    req->ki_pos = pos;

    if (pos > node->i_size) {
        i_size_write(node, pos);
        {
            struct cellfs_entry ent;
            if (fetch_entry(sb, ch->cell_id, &ent) == 0) {
                ent.content_sz = (u32)node->i_size;
                commit_entry(sb, ch->cell_id, &ent);
            }
        }
    }
    return done;
}

static const struct file_operations cell_data_fops = {
    .owner = THIS_MODULE,
    .read_iter = cell_read_iter,
    .write_iter = cell_write_iter,
    .llseek = generic_file_llseek,
};

static int cell_node_setattr(struct mnt_idmap *idmap, struct dentry *de,
                             struct iattr *ia)
{
    struct inode *node = d_inode(de);
    struct cell_handle *ch = CHANDLE(node);
    struct super_block *sb = node->i_sb;
    int err;

    err = setattr_prepare(idmap, de, ia);
    if (err)
        return err;

    if (ia->ia_valid & ATTR_SIZE) {
        loff_t ceiling = (loff_t)chunks_each * CELLFS_SECTOR;
        loff_t target = ia->ia_size;
        struct cellfs_entry ent;

        if (target > ceiling)
            return -ENOSPC;

        truncate_setsize(node, target);

        if (fetch_entry(sb, ch->cell_id, &ent) == 0) {
            ent.content_sz = (u32)target;
            commit_entry(sb, ch->cell_id, &ent);
        }
    }

    setattr_copy(idmap, node, ia);
    return 0;
}

static const struct inode_operations cell_node_iops = {
    .setattr = cell_node_setattr,
};

static struct inode *fabricate_inode(struct super_block *sb, int cid,
                                    const struct cellfs_entry *ent)
{
    struct cell_volume_info *vi = CVINFO(sb);
    struct cell_handle *ch;
    struct inode *node;
    int k;

    node = new_inode(sb);
    if (!node)
        return NULL;

    ch = kzalloc(sizeof(*ch), GFP_KERNEL);
    if (!ch) {
        iput(node);
        return NULL;
    }
    ch->cell_id = cid;
    for (k = 0; k < chunks_each && k < CELLFS_CHUNK_LIMIT; k++)
        ch->phys_chunks[k] = vi->dat_base + cid * chunks_each + k;

    node->i_ino = cid + 2;
    node->i_private = ch;
    node->i_mode = S_IFREG | 0666;
    node->i_op = &cell_node_iops;
    node->i_fop = &cell_data_fops;
    set_nlink(node, 1);
    i_size_write(node, le32_to_cpu(ent->content_sz));
    simple_inode_init_ts(node);

    return node;
}

static struct dentry *celldir_lookup(struct inode *parent, struct dentry *child,
                                     unsigned int fl)
{
    struct super_block *sb = parent->i_sb;
    struct cell_volume_info *vi = CVINFO(sb);
    struct cellfs_entry ent;
    struct inode *target = NULL;
    int cid;

    cid = decode_cell_name(&child->d_name);
    if (cid < 0 || cid >= (int)vi->total_cells)
        goto out;

    if (fetch_entry(sb, cid, &ent))
        goto out;

    if (le32_to_cpu(ent.flags) != CELL_OCCUPIED)
        goto out;

    target = fabricate_inode(sb, cid, &ent);
out:
    d_add(child, target);
    return NULL;
}

static int celldir_create(struct mnt_idmap *idmap, struct inode *parent,
                          struct dentry *child, umode_t mode, bool excl)
{
    struct super_block *sb = parent->i_sb;
    struct cell_volume_info *vi = CVINFO(sb);
    struct cellfs_entry ent;
    struct inode *node;
    int cid;

    cid = decode_cell_name(&child->d_name);
    if (cid < 0 || cid >= (int)vi->total_cells)
        return -EINVAL;

    if (fetch_entry(sb, cid, &ent))
        return -EIO;

    if (le32_to_cpu(ent.flags) == CELL_OCCUPIED)
        return -EEXIST;

    memset(&ent, 0, sizeof(ent));
    encode_cell_name(cid, ent.tag);
    ent.flags = cpu_to_le32(CELL_OCCUPIED);
    ent.content_sz = 0;

    if (commit_entry(sb, cid, &ent))
        return -EIO;

    node = fabricate_inode(sb, cid, &ent);
    if (!node)
        return -ENOMEM;

    d_instantiate(child, node);
    return 0;
}

static int celldir_unlink(struct inode *parent, struct dentry *victim)
{
    struct inode *node = d_inode(victim);
    struct cell_handle *ch = CHANDLE(node);
    struct super_block *sb = parent->i_sb;
    struct cellfs_entry ent;

    memset(&ent, 0, sizeof(ent));
    ent.flags = cpu_to_le32(CELL_VACANT);

    if (commit_entry(sb, ch->cell_id, &ent))
        return -EIO;

    drop_nlink(node);
    return 0;
}

static int celldir_iterate(struct file *fp, struct dir_context *ctx)
{
    struct inode *dir_node = file_inode(fp);
    struct super_block *sb = dir_node->i_sb;
    struct cell_volume_info *vi = CVINFO(sb);
    int cid;

    if (!dir_emit_dots(fp, ctx))
        return 0;

    for (cid = 0; cid < (int)vi->total_cells; cid++) {
        struct cellfs_entry ent;
        char display[CELLFS_NAME_TOTAL + 1];

        if (ctx->pos >= (loff_t)(cid + 2 + 1))
            continue;

        if (fetch_entry(sb, cid, &ent))
            return -EIO;

        if (le32_to_cpu(ent.flags) != CELL_OCCUPIED)
            continue;

        encode_cell_name(cid, display);
        if (!dir_emit(ctx, display, CELLFS_NAME_TOTAL, cid + 2, DT_REG))
            return 0;
        ctx->pos = cid + 2 + 1;
    }
    ctx->pos = vi->total_cells + 2 + 1;
    return 0;
}

static const struct file_operations celldir_fops = {
    .owner = THIS_MODULE,
    .iterate_shared = celldir_iterate,
    .llseek = generic_file_llseek,
};

static const struct inode_operations celldir_iops = {
    .lookup = celldir_lookup,
    .create = celldir_create,
    .unlink = celldir_unlink,
};

static void evict_cell_inode(struct inode *node)
{
    clear_inode(node);
    kfree(node->i_private);
    node->i_private = NULL;
}

static int volume_statfs(struct dentry *root, struct kstatfs *buf)
{
    struct super_block *sb = root->d_sb;
    struct cell_volume_info *vi = CVINFO(sb);

    buf->f_type = CELLFS_MAGIC;
    buf->f_bsize = CELLFS_SECTOR;
    buf->f_blocks = vi->dev_cap;
    buf->f_bfree = 0;
    buf->f_bavail = 0;
    buf->f_files = vi->total_cells;
    buf->f_ffree = 0;
    buf->f_namelen = CELLFS_NAME_TOTAL;
    return 0;
}

static const struct super_operations cellfs_sb_ops = {
    .statfs = volume_statfs,
    .evict_inode = evict_cell_inode,
};

static struct buffer_head *read_valid_header(struct super_block *sb, int where)
{
    struct buffer_head *bh;
    struct cellfs_header *hdr;

    bh = sb_bread(sb, where);
    if (!bh) {
        pr_warn("cellfs: failed reading header sector %d\n", where);
        return NULL;
    }
    hdr = (struct cellfs_header *)bh->b_data;

    if (le32_to_cpu(hdr->magic) != CELLFS_MAGIC) {
        pr_warn("cellfs: bad magic 0x%08x at sector %d\n",
                le32_to_cpu(hdr->magic), where);
        brelse(bh);
        return NULL;
    }
    if (le32_to_cpu(hdr->revision) != CELLFS_REVISION) {
        pr_warn("cellfs: revision %u unsupported at sector %d\n",
                le32_to_cpu(hdr->revision), where);
        brelse(bh);
        return NULL;
    }
    return bh;
}

static int cellfs_fill_super(struct super_block *sb, struct fs_context *fc)
{
    struct cell_volume_info *vi;
    struct buffer_head *bh;
    struct cellfs_header *hdr;
    struct inode *root_node;
    u32 disk_chunks, disk_label;

    if (!sb_set_blocksize(sb, CELLFS_SECTOR)) {
        pr_err("cellfs: cannot set block size %d\n", CELLFS_SECTOR);
        return -EINVAL;
    }

    bh = read_valid_header(sb, hdr_sector);
    if (!bh) {
        pr_warn("cellfs: primary header@%d invalid, trying mirror@%d\n",
                hdr_sector, mirror_sector);
        bh = read_valid_header(sb, mirror_sector);
    }
    if (!bh) {
        pr_err("cellfs: no valid superblock (primary@%d, mirror@%d)\n",
               hdr_sector, mirror_sector);
        return -EINVAL;
    }
    hdr = (struct cellfs_header *)bh->b_data;

    disk_label  = le32_to_cpu(hdr->label_capacity);
    disk_chunks = le32_to_cpu(hdr->chunks_per_cell);

    if (disk_chunks < 1 || disk_chunks > CELLFS_CHUNK_LIMIT) {
        pr_err("cellfs: invalid chunks_per_cell=%u on disk (limit %d)\n",
               disk_chunks, CELLFS_CHUNK_LIMIT);
        brelse(bh);
        return -EINVAL;
    }
    if (disk_label < 1 || disk_label > CELLFS_LABEL_MAX) {
        pr_err("cellfs: invalid label_capacity=%u on disk (limit %d)\n",
               disk_label, CELLFS_LABEL_MAX);
        brelse(bh);
        return -EINVAL;
    }

    if (disk_chunks != (u32)chunks_each) {
        pr_info("cellfs: adopting chunks_per_cell=%u from disk (param was %d)\n",
                disk_chunks, chunks_each);
        chunks_each = (int)disk_chunks;
    }
    if (disk_label != (u32)label_cap) {
        pr_info("cellfs: adopting label_capacity=%u from disk (param was %d)\n",
                disk_label, label_cap);
        label_cap = (int)disk_label;
    }

    vi = kzalloc(sizeof(*vi), GFP_KERNEL);
    if (!vi) {
        brelse(bh);
        return -ENOMEM;
    }

    vi->total_cells = le32_to_cpu(hdr->cell_count);
    vi->reg_base = le32_to_cpu(hdr->registry_start);
    vi->dat_base = le32_to_cpu(hdr->storage_start);
    vi->dev_cap = le64_to_cpu(hdr->device_sectors);
    brelse(bh);

    sb->s_fs_info = vi;
    sb->s_magic = CELLFS_MAGIC;
    sb->s_op = &cellfs_sb_ops;
    sb->s_maxbytes = (loff_t)chunks_each * CELLFS_SECTOR;

    root_node = new_inode(sb);
    if (!root_node) {
        kfree(vi);
        sb->s_fs_info = NULL;
        return -ENOMEM;
    }
    root_node->i_ino = 1;
    root_node->i_mode = S_IFDIR | 0755;
    root_node->i_op = &celldir_iops;
    root_node->i_fop = &celldir_fops;
    set_nlink(root_node, 2);
    simple_inode_init_ts(root_node);

    sb->s_root = d_make_root(root_node);
    if (!sb->s_root) {
        kfree(vi);
        sb->s_fs_info = NULL;
        return -ENOMEM;
    }

    pr_info("cellfs: mounted — %u cells, registry@%u, storage@%u, chunks=%d\n",
            vi->total_cells, vi->reg_base, vi->dat_base, chunks_each);
    return 0;
}

static int cellfs_get_tree(struct fs_context *fc)
{
    return get_tree_bdev(fc, cellfs_fill_super);
}

static const struct fs_context_operations cellfs_ctx_ops = {
    .get_tree = cellfs_get_tree,
};

static int cellfs_init_context(struct fs_context *fc)
{
    fc->ops = &cellfs_ctx_ops;
    return 0;
}

static void cellfs_kill_super(struct super_block *sb)
{
    struct cell_volume_info *vi = CVINFO(sb);
    kill_block_super(sb);
    kfree(vi);
}

static struct file_system_type cellfs_fstype = {
    .owner = THIS_MODULE,
    .name = "cellfs",
    .init_fs_context = cellfs_init_context,
    .kill_sb = cellfs_kill_super,
    .fs_flags = FS_REQUIRES_DEV,
};

static int __init cellfs_mod_init(void)
{
    int rc = register_filesystem(&cellfs_fstype);
    if (rc == 0)
        pr_info("cellfs: loaded [hdr=%d mirror=%d label=%d chunks=%d]\n",
                hdr_sector, mirror_sector, label_cap, chunks_each);
    return rc;
}

static void __exit cellfs_mod_exit(void)
{
    unregister_filesystem(&cellfs_fstype);
    pr_info("cellfs: unloaded\n");
}

module_init(cellfs_mod_init);
module_exit(cellfs_mod_exit);

MODULE_LICENSE("GPL");