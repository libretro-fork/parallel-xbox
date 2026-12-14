/* SPDX-License-Identifier: GPL-2.0-or-later */
/* Read-only preflight identity. It authorizes no RAM ownership or resume.
 * Loaded-RAM proof and a stopped commit remain separate mandatory steps. */
bool xemu_ngb_empty_mm_media_state(NgbEmptyMmState *out)
{
    if(!out||!bql_locked()||!ngb_ram_disc||xemu_ngb_retire_pending()||
       xemu_doa3_retire_pending())return false;
    BlockBackend *disc=ngb_ram_disc;uint64_t media;
    uint64_t generation=ngb_retire_clock.generation;
    uint64_t foreign_generation=xemu_doa3_retire_generation();
    bool qualified=ngb_ram_media;NgbEmptyMmState proposed;
    if(!lr_disk_retain_metadata_owner(disc,&media))return false;
    bool valid=ngb_empty_mm_media(disc,qualified,&proposed);
    int64_t after_bytes=valid?blk_getlength(disc):-1;
    valid=valid&&(proposed.title_id==UINT32_C(0x5443000d)||
                  proposed.title_id==UINT32_C(0x54430001))&&
        after_bytes>0&&(uint64_t)after_bytes==proposed.disc_bytes&&
        lr_disk_metadata_owner_current(disc,media)&&disc==ngb_ram_disc&&
        qualified==ngb_ram_media&&generation==ngb_retire_clock.generation&&
        foreign_generation==xemu_doa3_retire_generation()&&
        !xemu_ngb_retire_pending()&&!xemu_doa3_retire_pending();
    blk_unref(disc);
    if(!valid)return false;
    *out=proposed;return true;
}
