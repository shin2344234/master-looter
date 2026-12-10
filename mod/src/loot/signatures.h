#pragma once
// Every byte pattern and struct offset the loot engine knows about the game.
// Nothing here is an absolute address: patterns are re-scanned at load and the
// Status tab shows which resolved. Offsets are validated at runtime where they
// can be (the item table is checked against our own item database before use).
//
// Provenance: CDLoot 1.0.4 (event protocol, entity layout, ownership oracle,
// node arming, verified on exe 1.0.0.2760, all still resolving on 1.0.0.2850)
// and Trinity (table resolver
// anchoring, movement tick, guarded memory idioms). mod/scripts/sigcheck.py
// parses this file and reports hit counts against the installed exe, so keep
// the `kSig_` literals on single lines or as adjacent string literals only.

namespace ml::sig
{
    // --- Event system -------------------------------------------------------
    // tls_init followed 0x60 bytes later by desc_lookup (the two are matched
    // together because tls_init alone matches three times). The TLS index in
    // `mov edx, imm32` and the register byte at the very end move between
    // builds, so both are wildcards.
    inline constexpr const char* kSig_TlsDesc =
        "48 83 EC 28 BA ?? 00 00 00 65 48 8B 04 25 58 00 00 00 48 8B 08 8B 04 0A 39 05 ?? ?? ?? ?? "
        "7E ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 83 3D ?? ?? ?? ?? FF 75 ?? 48 8D 0D ?? ?? ?? ?? "
        "E8 ?? ?? ?? ?? 90 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 83 C4 28 C3 "
        "CC CC CC CC CC CC 40 56 45 33 C9 44 0F B7 ??";
    inline constexpr unsigned kOff_TlsDesc_DescLookup = 0x60;

    // void* alloc_event(0, u32 sizeCode). Static-TLS index in the prologue is a
    // wildcard. Since exe 1.0.0.3392 it calls the TLS init helper before reading
    // the thread block and inlines the event constructor; the first argument is
    // still spilled and never read, so alloc_event(0, size) is still the call.
    inline constexpr const char* kSig_AllocEvent =
        "48 89 5C 24 ?? 48 89 74 24 ?? 4C 89 44 24 ?? 48 89 4C 24 ?? 57 48 83 EC 30 8B F2 E8 ?? ?? ?? ?? "
        "BA ?? ?? 00 00 65 48 8B 04 25 58 00 00 00";

    // void enqueue(queue, event, desc, 0). Reads the TLS array in its prologue.
    // 1.0.0.3392 added the rsi spill and holds [rdx+0x38] in rdi.
    inline constexpr const char* kSig_Enqueue =
        "48 89 5C 24 08 48 89 74 24 20 57 48 83 EC 20 48 8B ?? 38 65 48 8B 04 25 58 00 00 00";

    // A call site that loads DESC_MASK (mov r8d,[rip]) and the event queue
    // global (mov r12,[rip]) around two calls. Both globals move every patch.
    inline constexpr const char* kSig_DescMaskQueue =
        "E8 ?? ?? ?? ?? 44 8B 05 ?? ?? ?? ?? 0F B7 54 24 ?? E8 ?? ?? ?? ?? 4C 8B 25";
    inline constexpr unsigned kOff_DescMask_Mov = 5;   // 7-byte `mov r8d, [rip+disp]`
    inline constexpr unsigned kOff_Queue_Mov    = 22;  // 7-byte `mov r12, [rip+disp]`

    // --- Game-thread pumps --------------------------------------------------
    // Primary: the per-tick movement integrator (Trinity's kSig_MoveUpdate).
    // Fires once per frame for the player on the game thread.
    inline constexpr const char* kSig_MoveUpdate = "48 8B C4 4C 89 48 ?? 48 89 50 ?? 55 41 56";
    // The same entry with another mod's five-byte jump over it, which is what
    // Trinity.asi does. The jump splits the second instruction, so both of its
    // leftover bytes are wildcards. The tail on its own matches six functions;
    // none of the other five has an E9 seven bytes before it.
    inline constexpr const char* kSig_MoveUpdateJumped = "E9 ?? ?? ?? ?? ?? ?? 48 89 50 ?? 55 41 56";

    // Fallback: the function CDLoot hooks as "area_sweep". The match lands 0x0F
    // bytes into the function on an instruction boundary (push rbp); it runs
    // thousands of times per second on the game thread. Register bytes after
    // the frame setup are wildcards.
    inline constexpr const char* kSig_AreaSweep =
        "55 41 54 41 55 41 56 41 57 48 8B EC 48 83 EC 50 C5 F8 29 74 24 40 4C 8B ?? 48 8B ?? 48 8B ?? 44 8B";

    // --- Gimmick state machine ----------------------------------------------
    // void set_state(ClientGimmickActorComponent*, u32 stateNameId). Records the
    // new state at +0x270, bumps the change counter at +0x358 (+0x350 before
    // 1.0.0.3392, when the component grew eight bytes), writes +0x27C when the id
    // is one the node's own chart declares, then tail-calls the virtual at vtable
    // +0x880. It is not the whole transition: the state's exit and enter
    // actions run in the caller above it. Hooked only to watch, so the mod can
    // learn which layer a real pickaxe swing comes through, and with which ids.
    // The `E8` is the refcounted-temp helper and moves between builds, and the
    // counter's displacement is a wildcard so the pattern holds on both layouts.
    // 1.0.0.3840 grew the component by 8 bytes at +0xF0 and by 8 more before
    // +0x300: the state moved to +0x278, the pointer after it to +0x288 and the
    // counter to +0x368. All four displacements are wildcards now, and
    // game::GimmickLayout reads them back out of the matched bytes, so every
    // gimmick field the mod reads past +0xF0 follows the build it runs on.
    inline constexpr const char* kSig_SetState =
        "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 20 57 48 83 EC 30 8B F2 48 8B D9 48 8B 41 08 "
        "48 8D 50 08 33 FF 48 85 C0 48 0F 44 D7 41 B0 01 48 8B 12 48 8D 4C 24 20 E8 ?? ?? ?? ?? "
        "90 8B AB ?? ?? 00 00 89 B3 ?? ?? 00 00 48 89 BB ?? ?? 00 00 FF 83 ?? ?? 00 00";
    // Where the four displacements sit in that match: the state, the same state
    // again (the store), and the change counter.
    inline constexpr unsigned kOff_SetState_StateDisp   = 61;
    inline constexpr unsigned kOff_SetState_CounterDisp = 80;
    // The same function from the nop after the helper call onward: the state
    // load, the state store, the pointer store and the counter increment. A
    // plugin that hooks set_state puts its own bytes over the first 58, and a
    // jump into a cave inside the game image is invisible to FindUnderPatch,
    // so the whole pattern found nothing and the mod read every gimmick at the
    // 3732 offsets, where the locked byte reads 1 on everything (issue #250,
    // 58 other plugins loaded). Unique on 1.0.0.3840 at set_state +0x3A. The
    // load and the store name the same field, and GimmickLayout checks that.
    inline constexpr const char* kSig_SetStateTail =
        "90 8B AB ?? ?? 00 00 89 B3 ?? ?? 00 00 48 89 BB ?? ?? 00 00 FF 83 ?? ?? 00 00";
    inline constexpr unsigned kOff_SetStateTail_Entry       = 0x3A; // tail match minus this is the entry
    inline constexpr unsigned kOff_SetStateTail_StateDisp   = 3;
    inline constexpr unsigned kOff_SetStateTail_StoreDisp   = 9;
    inline constexpr unsigned kOff_SetStateTail_CounterDisp = 22;
    // The state field and the change counter in the layout the mod was written
    // against (1.0.0.3732). Every other gimmick field the mod reads sits at a
    // fixed distance from one of the two: the trigger-name map at the state minus
    // 0x180, and the locked byte at the counter plus 0x92.
    inline constexpr unsigned kOff_Gimmick_State0   = 0x270;
    inline constexpr unsigned kOff_Gimmick_Counter0 = 0x358;
    inline constexpr unsigned kOff_Gimmick_TrigMap0 = 0xF0;
    // 1.0.0.3999 moved the trigger-name map by 0x18 while the state field moved
    // by 0x28, so it no longer sits at a fixed distance from the state. The
    // arm dispatcher loads its address as `lea rcx, [r15 + disp32]` at +0xC3
    // (disp32 at +0xC6), on 3850 and on 3999.
    inline constexpr unsigned kOff_ArmDispatch_TrigLea  = 0xC3;
    inline constexpr unsigned kOff_ArmDispatch_TrigDisp = 0xC6;

    // The find-or-append over the gimmick component's gather vector: a keyed
    // list of 0x28-byte entries whose data pointer is what Fill reads as the
    // node's gather data. The vector sat at +0xE0 on 1.0.0.3732 and at +0xE8
    // on 1.0.0.3840, where the 8 new bytes landed between the item data at
    // +0xC0 and this vector, not at +0xF0 as the note above says. The reset
    // virtual (+0x2401A10 on 3840) clears this vector's count at +0xF0 and the
    // next vector's at +0x150, 8 past both of the old ones, while the item
    // data at +0xC0 keeps its record shape (u16 type id at +8) at every read
    // site checked. Unique on 3840 with the displacement wildcarded; Fill read
    // +0xE0 there, found no gather data on any plant and never picked one.
    inline constexpr const char* kSig_GatherVec =
        "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 50 48 8D B9 ?? ?? 00 00 4C 8B 07 8B 47 08 "
        "48 8D 0C 80 4D 8D 0C C8 4D 39 C8 74 ?? 8B 02";
    inline constexpr unsigned kOff_GatherVec_Disp = 18;

    // The transition driver, vtable slot +0x7D8 of ClientGimmickActorComponent
    // (+0x7D0 before 1.0.0.3392, which added a slot at +0x2B0):
    //   drive(component, const Event* ev, void* instigator, bool* outChanged)
    // It does not take a target state. It takes an EVENT, asks the node's own
    // chart which transition that event fires from the current state, runs the
    // old state's exit actions, calls set_state once, then runs the new state's
    // enter actions. Hooked only to read the event id out of arg2, since that
    // id is the one thing neither the chart files nor the disassembly name.
    // 1.0.0.3392 stopped spilling rdx and moved the argument registers, so the
    // register bytes after the frame are wildcards.
    inline constexpr const char* kSig_StateDriver =
        "48 89 5C 24 18 4C 89 4C 24 20 55 56 57 41 54 41 55 41 56 41 57 "
        "48 8D AC 24 70 FF FF FF 48 81 EC 90 01 00 00 4D 8B ?? 4C 8B ?? 48 8B F9 "
        "33 ?? 89 ?? D0 00 00 00";

    // The game's GetInventoryHolder(actor): the holder of the bag an actor
    // actually uses. Most characters use their own, [[actor+0x68]+0xB8]. A
    // character whose row says so borrows another actor's instead: the actor
    // at [[actor+0xA0]+0xD0], and that actor's own [[+0x68]+0xB8]. Damiane and
    // Oongka do: their own holder is an empty 50-slot bag while everything
    // they pick up lands in the shared one. The mode comes from a character-table lookup that runs through
    // protected code, so the mod calls this rather than copying it, on the
    // game thread. The two calls are table lookups that move between builds.
    // 1.0.0.3392 passes the character row by value and moved both table
    // offsets (+0xBE and +0x5F before), so those two are wildcards.
    inline constexpr const char* kSig_InvHolder =
        "40 53 48 83 EC 20 48 8B 41 68 48 8B D9 48 8B 50 20 0F B7 52 30 E8 ?? ?? ?? ?? "
        "0F B7 90 ?? ?? 00 00 81 FA FF FF 00 00 75 04 B0 03 EB 09 E8 ?? ?? ?? ?? 0F B6 40 ?? 0F B6 C8 84 C0 74 ?? "
        "83 F9 01 75 ?? 48 8B 9B A0 00 00 00 48 85 DB 74 ?? 48 8B 9B D0 00 00 00";
    // 1.0.0.3663 passes the character row by pointer, and the compare against
    // 0xFFFF loads the constant first. Same function, unique at +0x23626F0.
    inline constexpr const char* kSig_InvHolder3663 =
        "40 53 48 83 EC 20 48 8B 41 68 48 8B D9 48 8B 48 20 0F B7 41 30 48 8D 4C 24 30 66 89 44 24 30 E8 ?? ?? ?? ?? "
        "48 8D 88 ?? ?? 00 00 B8 FF FF 00 00 66 39 01 75 04 B0 03 EB 09 E8 ?? ?? ?? ?? 0F B6 40 ?? 0F B6 C8 84 C0 74 ?? "
        "83 F9 01 75 ?? 48 8B 9B A0 00 00 00 48 85 DB 74 ?? 48 8B 9B D0 00 00 00";

    // 1.0.0.3840 hands the character table to the lookup in rcx and the row in
    // edx, falls back to the table's first record on a miss with a cmovne, and
    // reads the borrowed-bag mode from a byte at row+0xA4. Unique at +0x2437980.
    inline constexpr const char* kSig_InvHolder3840 =
        "40 53 48 83 EC 20 48 8B 41 68 48 8B D9 48 8B 0D ?? ?? ?? ?? 48 8B 50 20 0F B7 52 30 E8 ?? ?? ?? ?? "
        "48 8B 0D ?? ?? ?? ?? 48 85 C0 48 0F 45 C8 0F B7 91 ?? ?? 00 00 81 FA FF FF 00 00 75 04 B0 03 EB ?? "
        "48 8B 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 48 85 C0 48 0F 45 C8 0F B6 41 ?? 0F B6 C8 84 C0 74 ?? "
        "83 F9 01 75 ?? 48 8B 9B A0 00 00 00 48 85 DB 74 ?? 48 8B 9B D0 00 00 00";

    // How many item entities one drop-table row spawns. Watched, never called.
    //   if (!instigator) return 1;
    //   bonus = playerBuffFor(collectKey) + gimmickComponent[+0x1A0];
    //   return 1 + bonus/1000000 + (rand()%1000000 < bonus%1000000);
    // It has no direct callers: all three call sites reach it through a
    // one-instruction thunk, so hooking the body catches every drop in the game.
    // The pattern covers the prologue through the null-instigator early-out,
    // which is the branch worth watching. 1.0.0.3663 returns a loaded value
    // there instead of the constant 1, so the pattern stops at the jnz; it is
    // still unique in 3576 (+0xCB08C80) and 3663 (+0xCF51350).
    inline constexpr const char* kSig_DropCount =
        "48 89 5C 24 10 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 20 "
        "44 89 C3 48 89 D7 48 89 CE 48 85 C9 75";

    // Walks a gimmick's drop table and calls the count function once per row that
    // passes the row filter. A pickaxe swing gets two calls out of this, a break
    // driven through the state machine gets one, so whatever it skips is the bug.
    // 1.0.0.3392 spills rbx instead of r9 and no longer pushes it.
    inline constexpr const char* kSig_DropRows =
        "48 89 5C 24 08 4C 89 44 24 18 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 "
        "48 8D AC 24 90 E7 FF FF B8 70 19 00 00";

    // The 0x0821 descriptor callback: resolves the vein and the player from the
    // payload and hands the vein's component to the spawn routine.
    inline constexpr const char* kSig_DropCallback =
        "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 70 48 8B DA 49 8B 78 18 49 8B 30 "
        "44 8B 47 03 48 8D 54 24 30";

    // --- Ownership oracle ---------------------------------------------------
    // bool own_check(ctx, player, target, tag, 7): the same call the game makes
    // to decide between "Take" and "Steal". ctx and tag are captured from the
    // game's own first calls. Pattern runs to the read of the 5th argument.
    inline constexpr const char* kSig_OwnCheck =
        "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 18 55 41 54 41 55 41 56 41 57 48 8B EC "
        "48 81 EC 80 00 00 00 49 8B ?? 4C 8B ?? 4C 8B ?? 0F B6 7D 50";
    // Under another mod's entry jump, as Trinity.asi leaves it. The jump
    // replaces the first instruction exactly, and the rest is unique alone.
    inline constexpr const char* kSig_OwnCheckJumped =
        "E9 ?? ?? ?? ?? 48 89 74 24 10 48 89 7C 24 18 55 41 54 41 55 41 56 41 57 48 8B EC "
        "48 81 EC 80 00 00 00 49 8B ?? 4C 8B ?? 4C 8B ?? 0F B6 7D 50";
    // Under any other patch, found from the one call site that tests the
    // answer this way: mov rcx, [rcx+0x120]; call own_check; test al, al;
    // jz +5; mov dil, 2 (jz +4; mov bl, 2 before 1.0.0.3392). CDAutoLoot writes `mov rax, imm64; jmp rax` over the
    // first fifteen bytes, which neither pattern above survives. The call
    // names the function whatever its entry holds, and the body from +15 on,
    // past anything a fifteen-byte patch covers, confirms it. Both are unique
    // in exe 1.0.0.3392 and agree on +0x27FBCD0.
    inline constexpr const char* kSig_OwnCheckCaller = "48 8B 89 20 01 00 00 E8 ?? ?? ?? ?? 84 C0 74 05 40 B7 02";
    // 1.0.0.3663 went back to the older tail, unique at +0x2DA26DA.
    inline constexpr const char* kSig_OwnCheckCaller3663 = "48 8B 89 20 01 00 00 E8 ?? ?? ?? ?? 84 C0 74 04 B3 02";
    // 1.0.0.3840 keeps the answer in a stack byte, `mov byte [rbp+0x68], 2`. The
    // displacement is a wildcard since 1.0.0.3999, where it is +0x70.
    inline constexpr const char* kSig_OwnCheckCaller3840 = "48 8B 89 20 01 00 00 E8 ?? ?? ?? ?? 84 C0 74 06 C6 45 ?? 02";
    inline constexpr unsigned    kOff_OwnCheckCaller_Call = 7;
    inline constexpr const char* kSig_OwnCheckBody =
        "55 41 54 41 55 41 56 41 57 48 8B EC 48 81 EC 80 00 00 00 49 8B ?? 4C 8B ?? 4C 8B ?? 0F B6 7D 50";
    inline constexpr unsigned    kOff_OwnCheckBody = 15;

    // --- The character being controlled ------------------------------------
    // The one call site that fetches the local actor through the game's
    // services object: mov rcx, [rip+X]; mov rcx, [rcx+10h]; call accessor;
    // nop; cmp [rbp+0xC0], r13b; je. Crimson Route resolves the controlled
    // character the same way. The accessor reads a controller at [rcx+58h]
    // and its actor at [controller+0D8h]; both displacements are read out of
    // its own instructions at run time. Unique in exe 1.0.0.3392 at
    // +0xB8F5C8, global +0x71ACBC8, accessor +0x99C250. The compare read
    // [rbp+0] before that build, which is the byte that broke. 1.0.0.3663
    // compares r12b, so the ModRM byte is a wildcard; unique at +0xBC9D88.
    inline constexpr const char* kSig_ControlSite =
        "48 8B 0D ?? ?? ?? ?? 48 8B 49 10 E8 ?? ?? ?? ?? 90 44 38 ?? C0 00 00 00 0F 84";
    inline constexpr unsigned kOff_ControlSite_Call = 11;
    inline constexpr unsigned kOff_ControlSite_Svc  = 0x10;

    // --- Node arming --------------------------------------------------------
    // void arm(gimmickComponent, u8 mode, const u32* nameId)
    //
    // Three arguments, not four: r9 is never spilled to its home slot and its
    // first touch at +0x205CD92 is a write, so whatever is passed there is
    // ignored. The third is dereferenced as a u32 at +0x205CD83 and used to
    // look up a row; point it at zero and the routine takes a broad path over
    // the node's own keys instead. It writes exactly one byte, the mode, onto
    // a named trigger, and lets the game react; on a lookup miss it writes
    // nothing and reports nothing, which is why a refused arm is silent.
    inline constexpr const char* kSig_ArmDispatch =
        "88 54 24 10 48 89 4C 24 08 53 55 56 57 41 54 41 55 41 56 41 57 48 83 EC 58 49 8B ?? 44 0F B6 ?? 4C 8B ??";

    // --- Data tables --------------------------------------------------------
    // Table resolvers are ~120 clones of one template; each is told apart by the
    // `lea r8, [rip+"<tablename>"]` inside it. Since exe 1.0.0.3392 a resolver
    // takes its row by value in edx and builds its frame through r11:
    //   mov r11, rsp | mov [r11+8], rbx | mov [r11+0x18], rbp | push rsi, rdi,
    //   r14 | sub rsp, 0x60 | mov edi, edx | mov rbx, cs:<table global>
    // Three resolvers, characterinfo among them, sit in the .code section with
    // other encodings of the first and sixth instructions (49 89 E3, 89 D7),
    // so those bytes are wildcards. 130 resolvers match on 3392.
    inline constexpr const char* kSig_LeaR8Rip = "4C 8D 05 ?? ?? ?? ??";
    inline constexpr const char* kSig_TableResolver16 =
        "?? ?? ?? 49 89 5B 08 49 89 6B 18 56 57 41 56 48 83 EC ?? ?? ?? 48 8B 1D";
    inline constexpr unsigned kOff_TableResolver_MovGlobal = 0x15; // `mov rbx, cs:<table global>`

    // Every static table is addressed the same way: the table global is loaded,
    // the row is bounds-checked against the count at +8, then used to index the
    // def array. Anchoring on that sequence instead of one function prologue
    // enumerates every table in the image (154 on 1.0.0.3392), which is how an
    // unknown id can be tried against all of them. Before 3392 the row was read
    // with a movzx in front of the mov; it arrives in edx now, so the pattern
    // starts at the mov.
    //   mov rbx, cs:<table> | cmp r32, [rbx+8] | jae
    inline constexpr const char* kSig_TableIndex = "48 8B 1D ?? ?? ?? ?? 3B ?? 08 0F 83";
    inline constexpr unsigned kOff_TableIndex_MovGlobal = 0;   // 7-byte `mov rbx, [rip+disp]`
    // Exe 1.0.0.3663 rebuilt the table container. Every getter is one template
    // now, 120 of them, and takes its row by pointer:
    //   sub rsp, 0x28 | movzx r8d, word [rcx] | mov rcx, cs:<table global>
    //   | cmp r8d, [rcx+0x28] | jb
    // The table's name is no longer inside the getter. A row the game has not
    // built yet has a zero def, and the getter calls that table's loader,
    // which names its table with the first `lea r8` it holds and reads the
    // name object from [table+8]. So the getter pattern lists every table and
    // the loader it calls names it.
    inline constexpr const char* kSig_TableGetterPtr =
        "48 83 EC 28 44 0F B7 01 48 8B 0D ?? ?? ?? ?? 44 3B 41 28 72";
    inline constexpr unsigned kOff_TableGetter_MovGlobal = 0x08; // `mov rcx, cs:<table global>`
    // The iteminfo getter is the game's item lookup by row (+0x3DAF10 on
    // 3663), which item mods hook. A five-byte E9 over its entry hides it from
    // the pattern above and every item name goes with it, which is what
    // Fyreon87's logs on 15 November 2026 showed with 36 plugins loaded. The
    // jump covers the first two instructions and leaves the table global's
    // mov at +8 whole, so this form reads the global past the jump.
    inline constexpr const char* kSig_TableGetterPtrJumped =
        "E9 ?? ?? ?? ?? ?? ?? ?? 48 8B 0D ?? ?? ?? ?? 44 3B 41 28 72";
    // A longer jump covers the global itself. This is the getter from its
    // compare onward, used only to name what sits over a getter that neither
    // form found. 142 hits on 3663, all getters, filtered by table name.
    inline constexpr const char* kSig_TableGetterBody =
        "44 3B 41 28 72 0C 48 8B 05 ?? ?? ?? ?? 48 83 C4 28 C3 48 8B 41 20";
    inline constexpr unsigned kOff_TableGetterBody = 0x0F; // the compare's offset in the getter
    inline constexpr unsigned kMax_TableGetterToCall     = 0x50; // the loader call sits at +0x3F on 3663
    inline constexpr unsigned kMax_LeaToPrologue = 0x180;

    // Exe 1.0.0.3840 rebuilt the table container once more. Every getter takes
    // the table object in rcx and the row in edx; the global is no longer in the
    // getter. The object holds an entry array at +0x18, 0x30 bytes an entry, a
    // u32 count at +0x20. An entry is {u32 key at +0, string object at +8, body
    // offset +0x10, body size +0x14, file byte +0x18, def at +0x20, expiry at
    // +0x28}. The string key lives in the entry, no longer in the def, and is
    // present as soon as the header is read. Every manager class has a virtual at
    // vtable slot 2 that is `mov [rip+global], rcx; ret`, which names its global.
    inline constexpr const char* kSig_TableGetter3840 =
        "48 89 5C 24 08 48 89 6C 24 18 48 89 74 24 20 57 48 83 EC 30 8B EA 48 8B F1 3B 51 20 0F 83";
    inline constexpr const char* kSig_ManagerSetter3840 = "48 89 0D ?? ?? ?? ?? C3";
    inline constexpr unsigned kOff_Table3840_Entries   = 0x18;
    inline constexpr unsigned kOff_Table3840_Count     = 0x20;
    inline constexpr unsigned kTable3840_EntryStride   = 0x30;
    inline constexpr unsigned kOff_Entry3840_Key       = 0x00;
    inline constexpr unsigned kOff_Entry3840_Name      = 0x08;
    inline constexpr unsigned kOff_Entry3840_Def       = 0x20;
    inline constexpr unsigned kVtSlot_ManagerSetter    = 2;
    inline constexpr const char* kRtti_CharacterInfoManager   = ".?AVCharacterInfoManager@pa@@";
    inline constexpr const char* kRtti_InteractionInfoManager = ".?AVInteractionInfoManager@pa@@";
    inline constexpr const char* kRtti_InventoryInfoManager   = ".?AVInventoryInfoManager@pa@@";

    inline constexpr const char* kStr_ItemInfoTable    = "iteminfo";
    inline constexpr const char* kStr_GimmickInfoTable = "gimmickinfo";
    // The class of the object each of those table globals holds, from RTTI.
    // Used only when a patch over the getter covers the global's mov.
    inline constexpr const char* kRtti_ItemInfoManager    = ".?AVItemInfoManager@pa@@";
    inline constexpr const char* kRtti_GimmickInfoManager = ".?AVGimmickInfoManager@pa@@";
    // Table object: +0x08 u32 row count; def[] pointer at +0x50 (Trinity, build
    // 2026-08) or +0x58 (CDLoot, build 2760). Probed at runtime against our
    // item database; whichever offset yields matching string keys wins.
    inline constexpr unsigned kOff_Table_Count   = 0x08;
    inline constexpr unsigned kOff_Table_DefsA   = 0x58;
    inline constexpr unsigned kOff_Table_DefsB   = 0x50;
    // The 16-bit key map behind each table, read by every lookup that turns a
    // key into a row: a flag, a bucket count, a bucket array (0x100 bytes per
    // bucket) and a node array. Counted on both builds by the
    // `mov r10, cs:<table> | cmp [r10+flag], 0 | je | mov ecx, [r10+count]`
    // head: 119 sites at 6C/68 on 3576, 145 at 54/50 on 3663, and none of the
    // other pair on either.
    inline constexpr unsigned kOff_Table_MapFlag    = 0x6C;
    inline constexpr unsigned kOff_Table_MapBuckets = 0x68;
    inline constexpr unsigned kOff_Table_MapArray   = 0x78;
    inline constexpr unsigned kOff_Table_MapNodes   = 0x80;
    // The same table on 1.0.0.3663: name object at +0x08, an entry array at
    // +0x20 with the row count at +0x28, 0x18 bytes an entry and the def at
    // entry+8. A zero def is a row not built yet, not a dead row. The map
    // moved to +0x54, +0x50, +0x60 and +0x68.
    inline constexpr unsigned kOff_Table3663_Entries    = 0x20;
    inline constexpr unsigned kOff_Table3663_Count      = 0x28;
    inline constexpr unsigned kTable3663_EntryStride    = 0x18;
    inline constexpr unsigned kOff_Table3663_EntryDef   = 0x08;
    inline constexpr unsigned kOff_Table3663_MapFlag    = 0x54;
    inline constexpr unsigned kOff_Table3663_MapBuckets = 0x50;
    inline constexpr unsigned kOff_Table3663_MapArray   = 0x60;
    inline constexpr unsigned kOff_Table3663_MapNodes   = 0x68;
    // A def record opens with its string key since 1.0.0.3392, and the numeric
    // key follows it at +0x08; before that the key came first and the string
    // key sat at +0x08. Read from the loaders of ItemInfo, InventoryInfo,
    // InteractionInfo, CharacterInfo, StatusInfo and SkillInfo. GimmickInfo is
    // the exception: its loader stores the string key at +0x08 on 3392 (+0x10
    // on 2976, which the gimmick fallback below never accounted for).
    inline constexpr unsigned kOff_Def_StringKey        = 0x00; // -> string object -> char*
    inline constexpr unsigned kOff_GimmickDef_StringKey = 0x08;
    inline constexpr unsigned kOff_Def_Key16            = 0x08; // u16 _key where the key is 16 bits wide

    // --- RTTI anchors -------------------------------------------------------
    inline constexpr const char* kRtti_ActorManager = ".?AVClientActorManager@pa@@";
    inline constexpr const char* kCls_Status  = "ClientStatusActorComponent";
    inline constexpr const char* kCls_Gimmick = "ClientGimmickActorComponent";
    inline constexpr const char* kCls_Ai      = "ClientAiActorComponent";

    // The game asks a condition object whether a pet may loot, and the answer
    // is the last slot of that object's vtable. The slot before it is a stub
    // that hands back the condition's own label, which is what the install
    // searches for, so no slot index is written down here. Found 11 September
    // 2026 from the RTTI name in the exe, after the 2.02.00 patch moved the
    // address the old note recorded.
    //
    // One condition is not enough. The table row that lets a pet loot,
    // conditioninfo 33 (30 before 1.0.0.3392), InteractionTarget_PetLooting, reads:
    //
    //   (checkDead() && hasLootItem() && isLootable() && HasInteraction(Dead_Loot_Pet))
    //   || (IsPetLooting() && HasInteraction(Pet_LootingItem) && !IsCrimeTarget() && ...)
    //
    // The second half is a pet picking a loose item off the ground and the
    // first is a pet looting a body, and only the second passes through
    // IsPetLooting. The body half is refused through HasInteraction instead,
    // which keeps its argument as a 16-bit interaction row. Both Dead_Loot_Pet
    // and Pet_LootingItem appear in that one row of conditioninfo and nowhere
    // else in the table, so refusing the row cannot touch anything a person does.
    inline constexpr const char* kRtti_CondPetLooting     = ".?AVConditionData_IsPetLooting@pa@@";
    inline constexpr const char* kLabel_PetLooting        = "IsPetLooting()";
    inline constexpr const char* kRtti_CondHasInteraction = ".?AVConditionData_HasInteraction@pa@@";
    inline constexpr const char* kLabel_HasInteraction    = "HasInteraction()";
    // Position of Dead_Loot_Pet in interactioninfo.staticinfoheader, which is
    // the id the game passes around, the same convention as an item row: logs
    // from 1.0.0.2976 show the game asking about rows 29, 40 and 218, which are
    // Gimmick_Collect, Animal_Hunt and Pet_LootingItem at those positions. The
    // row is looked up by name at run time (game::RowByKey) and this is
    // only the fallback when the table cannot be read. 34 on 1.0.0.3392. The 12
    // written here before was Dead_Loot_Swim on 1.0.0.2976, where Dead_Loot_Pet
    // was 13, so on that build the body half of the pet switch refused the
    // wrong row. Exe 1.0.0.3840 put one row in front of it, so it is 35 there
    // (34 on 3732), and its row index in the 3840 record agrees with that
    // position; the fallback is chosen by table layout.
    inline constexpr const char*    kStr_InteractionTable    = "interactioninfo";
    inline constexpr const char*    kRowKey_DeadLootPet      = "Dead_Loot_Pet";
    inline constexpr unsigned short kInteraction_DeadLootPet = 34;
    inline constexpr unsigned short kInteraction_DeadLootPet3840 = 35;
    // Exe 1.0.0.3999 put one more row in front of it (interactioninfo has 478
    // rows against 477 on 3850), so 36 there.
    inline constexpr unsigned short kInteraction_DeadLootPet3999 = 36;

    // Event descriptor classes (ids are looked up by class name at runtime).
    inline constexpr const char* kDesc_Search = "TrocTrProcessLootingDeadDropOnceTimer";
    inline constexpr const char* kDesc_PickUp = "TrocTrProcessPickUpItemOnceTimer";
    inline constexpr const char* kDesc_Catch  = "TrocTrPushCharacterToInventoryOnceTimer";

    // Exe 1.0.0.3999 carries no RTTI for the game's own classes: 1,665 ".?AV"
    // names are left in the image, none of them a game class, and a vtable's
    // slot -1 holds code where the object locator used to be. A class is found
    // by a function it holds instead. Each pattern below is a function that
    // sits in exactly one vtable on 3850 and on 3999, with the slot it sits in.
    // Search the image's data for a pointer to the function and take the
    // address minus eight times the slot. RTTI stays first on older builds.
    inline constexpr const char* kSig_VtActorMgr =
        "48 89 5C 24 08 48 89 54 24 10 55 56 57 41 56 41 57 48 83 EC 30 41 8B F8 "
        "48 8B F2 48 8B E9 45 33 FF 44 89 7C 24 20 45 85 C0 75 ?? 48 8D 0D ?? ?? "
        "?? ?? 48 89 0A 4C 89 7A 08 66 44 89 7A 10 4C 89 7A 18 48 8D 05 ?? ?? ?? "
        "?? 48 89 02 48 8D 05 ?? ?? ?? ?? 48 89 02 C7 44 24 20 01 00 00 00";
    inline constexpr unsigned kVtSlot_ActorMgr = 3;
    inline constexpr const char* kSig_VtStatus =
        "48 89 5C 24 10 48 89 74 24 18 57 48 83 EC 40 C5 F8 29 74 24 30 49 8B D8 "
        "C5 F8 28 F1 48 8B F9 E8 ?? ?? ?? ??";
    inline constexpr unsigned kVtSlot_Status = 31;
    inline constexpr const char* kSig_VtGimmick =
        "48 89 5C 24 08 48 89 6C 24 18 56 57 41 56 48 81 EC 30 04 00 00 49 8B C1 "
        "41 0F B6 F0 4C 8B F2 48 8B E9";
    // The gimmick component's vtable has four more entries in front on 3999
    // than on 3850: the function is slot 122 of the 3850 table and slot 126
    // of the 3999 one (its constructor stores the address 0x20 below the
    // table the 3850 slots line up with). These slots are for 3999 and later.
    inline constexpr unsigned kVtSlot_Gimmick = 126;
    inline constexpr const char* kSig_VtAi =
        "48 89 5C 24 08 48 89 74 24 18 57 48 83 EC 50 48 8B D9 33 F6 48 8D 54 24 "
        "28 48 8B 0D ?? ?? ?? ?? 48 8B 49 30";
    inline constexpr unsigned kVtSlot_Ai = 42;
    inline constexpr const char* kSig_HandlerSearch =
        "48 89 74 24 08 55 57 41 56 48 8D 6C 24 B9 48 81 EC C0 00 00 00 48 8B FA "
        "49 8B 40 18";
    inline constexpr const char* kSig_HandlerCatch =
        "48 89 5C 24 08 48 89 74 24 10 48 89 7C 24 20 41 56 48 83 EC 70 4C 8B F2 "
        "49 8B 78 18";
    inline constexpr const char* kSig_HandlerDelete =
        "48 89 5C 24 08 48 89 74 24 18 48 89 7C 24 20 55 41 54 41 55 41 56 41 57 "
        "48 8D 6C 24 C9 48 81 EC D0 00 00 00 4C";
    inline constexpr const char* kSig_HandlerReward =
        "48 89 5C 24 08 48 89 54 24 10 55 56 57 41 54 41 55 41 56 41 57 48 8B EC "
        "48 81 EC 80 00 00 00 49";
    inline constexpr const char* kSig_HandlerDiscard =
        "48 89 5C 24 08 55 56 57 41 54 41 55 41 56 41 57 48 8D AC 24 30 FF FF FF "
        "48 81 EC E0 01 00 00 49 8B D8 48 8B FA 4C 8B F9 4D 8B 70 18 41 0F B7 4E "
        "03 41 0F B7 40 10 48 83 E8 05 48 3B C1 0F 85 ?? ?? ?? ?? 41 80 78 38 00 "
        "75 ?? B8 C1 7F 00 00 66 3B C1 0F 82 ?? ?? ?? ?? 41 80 7F 21 00 74 ?? 33 "
        "F6 89 32 E9 ?? ?? ?? ?? 48 8D 4D F0 E8 ?? ?? ?? ?? C5 FB 10 05 ?? ?? ?? "
        "?? C5 FB 11 45 78 8B 05 ?? ?? ?? ?? 89 85 80 00 00 00 C5 E8 57 D2 C5 FA "
        "11 95 84 00 00 00 C5 FA 11 95 88 00 00 00 C5 FA 11 95 8C 00 00 00 C5 FC "
        "28 05 ?? ?? ?? ?? C5 FC 11 85 90 00 00 00 C5 FA 11 95 B0 00 00 00 C5 FA "
        "11 95 B4 00 00 00 C5 FA 11 95 B8 00 00 00 33 F6 89 B5 BC 00 00 00 48 89 "
        "B5 C0 00 00 00 C5 FA 11 95 C8 00 00 00 66 89 B5 CC 00 00 00 41 0F B7 4E "
        "03 4C 8D 25 ?? ?? ?? ?? 4C 89 65 80 40 88 75 88 48 89 75 90 48 89 75 98 "
        "4C 8D 2D ?? ?? ?? ?? 4C 89 6D 80 49 8D 46 05 48 89 45 A0 89 4D A8 89 75 "
        "AC 48 8B 45 80 4C 8B 48 28 48 8D 05 ?? ?? ?? ?? 41 B8 02 00 00 00 48 8D "
        "95 20 01 00 00 48 8D 4D 80 C5 F8 77 4C 3B C8 75 ?? E8 ?? ?? ?? ?? EB ?? "
        "41 FF D1 84 C0 75 ?? 8B 05 ?? ?? ?? ?? 89 07 4C 89 6D 80 4C 89 65 80 E9 "
        "?? ?? ?? ?? 48 8B 45 80 4C 8B 48 28 48 8D 05 ?? ?? ?? ?? 4C 3B C8 0F 84 "
        "?? ?? ?? ?? 41 B8 02 00 00 00 48 8D 95 28 01 00 00 48 8D 4D 80 41 FF D1 "
        "84 C0 0F 84 ?? ?? ?? ?? 48 8B 45 80 4C 8B 48 28 48 8D 05 ?? ?? ?? ?? 4C "
        "3B C8 0F 84 ?? ?? ?? ?? 41 B8 08";
    inline constexpr const char* kSig_HandlerPickUp =
        "48 89 5C 24 08 48 89 74 24 10 55 57 41 56 48 89 E5 48 83 EC 70 49 89 D6 "
        "49 8B 78 18";

    // The same idea for the descriptors' handler, vtable slot 2 of every
    // TrocTr descriptor class. kSig_DropCallback is the handler of
    // TrocTrDropItemOnGimmickBreakOnceTimer. The pick-up handler's slot holds
    // a jump thunk on both builds, so kSig_HandlerPickUp names the function the
    // thunk jumps to.
    inline constexpr unsigned kVtSlot_Handler = 2;

    // --- Entity layout (2474 through 2760) ----------------------------------
    inline constexpr unsigned kOff_Ent_Eid       = 0x60; // u32; top byte 0xA0 player, 0xB0 world object
    inline constexpr unsigned kOff_Ent_Comps     = 0x68; // -> component slot array
    inline constexpr unsigned kOff_Ent_TypeInfo  = 0x88; // -> descriptor; tag byte at +1 (6 item, 7 plant)
    inline constexpr unsigned kOff_Ent_Route     = 0x90; // u32 session/route id
    inline constexpr unsigned kComps_SlotsEnd    = 0x80; // component pointers live in [0, 0x80)
    inline constexpr unsigned kOff_Comps_Transform = 0x1A0;
    inline constexpr unsigned kOff_Comps_InvHolder = 0xB8;
    inline constexpr unsigned kOff_Tf_Pos        = 0xB4; // 3 floats, parent-relative
    inline constexpr unsigned kOff_Tf_ParentEid  = 0xC8; // u32, 0xFFFFFFFF none
    inline constexpr unsigned kOff_Tf_ParentPos  = 0xEC; // 3 floats, parent world position
    // 1.0.0.3392 put 0x20 bytes into the status component somewhere between
    // the creature row at +0x30, which still reads, and the dead flag. Byte
    // reads at +0x273 fell from 333 sites in 2976 to 22, +0x293 rose from 9 to
    // 334, and 104 of the old sites reappear byte for byte with +0x293 in them
    // against 2 with +0x273. cat2 votes the same way, 35 against 20. cat is
    // only ever logged and is assumed to move with them. Until then every
    // body read dead 0 and cat 00/00, so nothing was ever searched.
    inline constexpr unsigned kOff_Status_Dead   = 0x293; // u8 == 1 corpse (0x273 on 2976)
    inline constexpr unsigned kOff_Status_Cat    = 0x2E8; // u8 legacy category (quest 1, shop 0xF, decor 0x11) (0x2C8)
    inline constexpr unsigned kOff_Status_Cat2   = 0x2F0; // u8: 0x09 small creature, 0x05 fish, 0x0C beast, 0x11 worn (0x2D0)
    inline constexpr unsigned kOff_Gimmick_ItemData   = 0xC0; // -> {u32 instanceId, .., u16 typeId @+8}
    // The 1.0.0.3732 offset. Read through game::GimGatherOff(), which takes it
    // from kSig_GatherVec on the running build (0xE8 on 1.0.0.3840).
    inline constexpr unsigned kOff_Gimmick_GatherData = 0xE0; // -> {u16 typeId, .., u8 kind @+5}
    inline constexpr unsigned kOff_Gimmick_NodeName   = 0x68; // -> string object -> char*
    // The node's own prefab path, the only durable name it has: the reported
    // type id changes between sessions. Two routes to the same string; the
    // first is the one every node in the 2026-09-06 probe answered on.
    inline constexpr unsigned kOff_Gimmick_Prefab     = 0x18; // -> object
    inline constexpr unsigned kOff_Prefab_Path        = 0x38; // -> string object -> char*
    inline constexpr unsigned kOff_Gimmick_PrefabAlt  = 0x58;
    inline constexpr unsigned kOff_PrefabAlt_Path     = 0x18;
    // The component grew eight bytes between +0x338 and +0x350 in 1.0.0.3392
    // and every field from +0x358 on moved by 8, so +0x3E2 became +0x3EA. The
    // constructor stores and set_state's +0x3E0 -> +0x3E8 show the shift; no
    // instruction reading this byte has been found in either build.
    inline constexpr unsigned kOff_Gimmick_Locked     = 0x3EA; // u8
    inline constexpr unsigned kOff_Mgr_ListsBegin = 0x100; // {u32 count, u32 cap, ptr} triples probed in
    inline constexpr unsigned kOff_Mgr_ListsEnd   = 0x200; // this window; the entity list sat at +0x190

    // Inventory holder walk (CDLoot, confirmed by Trinity's layout).
    inline constexpr unsigned kOff_Inv_Buckets   = 0x18;
    inline constexpr unsigned kOff_Inv_BucketN   = 0x20;
    inline constexpr unsigned kOff_Bucket_Slots  = 0x00;
    inline constexpr unsigned kOff_Bucket_SlotN  = 0x08; // u16
    inline constexpr unsigned kInv_SlotStride    = 0xC8;
    // The carried bag is bucket 0: the only one whose contents move as the
    // player picks things up. How full it is sits in two u16 fields side by
    // side, found on 2.01.00 by sampling the structure while the bag filled
    // and emptied (the bag stopped at 98 every time, and 98 is what +0x14
    // holds). Both are validated before use and the behaviour check stands in
    // when they read as nonsense.
    inline constexpr unsigned kInv_BagBucket    = 0;
    inline constexpr unsigned kOff_Bucket_Used  = 0x12; // u16, occupied slots
    inline constexpr unsigned kOff_Bucket_Cap   = 0x14; // u16, how many it holds
    inline constexpr unsigned kOff_Slot_TypeId   = 0x08; // u16, 0xFFFF empty

    // The game builds the ownership call's first argument the same way at six
    // of its nine call sites: mov rcx,[actor+0x68]; mov rcx,[rcx+0x120]. If
    // that chain gives the same pointer the game passes, the mod can work it
    // out from the player instead of waiting to watch a call go by. Observed
    // and logged for now, not used.
    inline constexpr unsigned kOff_Own_CtxHolder = 0x68;
    inline constexpr unsigned kOff_Own_CtxField  = 0x120;

    // The last instruction before the game calls the ownership routine, at six
    // of its nine call sites: mov rcx, [rcx+0x120]; call own_check. Finding it
    // gives the fourth argument, which every one of those six passes the same
    // pointer for, from a lea a little further back. With that and the context
    // above, the mod can ask the question itself instead of waiting to watch
    // the game ask it.
    inline constexpr const char* kSig_OwnCallSite = "48 8B 89 20 01 00 00 E8 ?? ?? ?? ??";
    inline constexpr unsigned kOff_OwnCallSite_Call = 7;    // the E8
    inline constexpr unsigned kMax_OwnCallSite_Back = 0x40; // how far back the lea r9 sits

    // Issue #124, the game's item log on the right of the screen. The routine
    // that hands a finished batch of pickup lines to the UI (+0xA478D10 on
    // 1.0.0.3732, reached by a jmp from +0x11954F0) looks up "ItemLogView"
    // and pushes each item line onto the panel's pending queue at panel+0x158
    // with a generic queue push, then tests the queue's count at +0x160 and
    // the panel's two flags at +0x1D0 and +0x1D1 to decide whether to show it.
    // This is that push and those tests, unique in the exe. The push has about
    // seventy other callers, so the mod redirects this one call and not the
    // function. Money lines go to "MoneyLogView" by another call and are not
    // touched. See docs/investigations/ITEMLOG.md.
    inline constexpr const char* kSig_ItemLogPush = "48 8D 8B 58 01 00 00 48 89 F2 E8 ?? ?? ?? ?? 44 39 BB 60 01 00 00 75 ?? 44 38 BB D0 01 00 00 74 ?? 44 38 BB D1 01 00 00";
    inline constexpr unsigned kOff_ItemLogPush_Call = 10;   // the E8
    // The line itself, an ItemLogData: +8 is 0 for an item line, +0x20 the
    // u16 item row and +0x28 the count.
    inline constexpr unsigned kOff_ItemLog_Row   = 0x20;
    inline constexpr unsigned kOff_ItemLog_Count = 0x28;
    // GroupItemLog, issue #253. The rest of the line, from the builders at
    // +0xFA4020 and +0xFA40C0 on 1.0.0.3850: a second copy of the count, a
    // qword the plain builder zeroes, a category byte, a u16 beside it, and a
    // u16 both builders set to 0xFFFF. itemlog_merge.h has the whole layout.
    inline constexpr unsigned kOff_ItemLog_CountCopy  = 0xE0;
    inline constexpr unsigned kOff_ItemLog_Annotation = 0xE8;
    inline constexpr unsigned kOff_ItemLog_Category   = 0xF0;
    inline constexpr unsigned kOff_ItemLog_Qualifier  = 0xF2;
    inline constexpr unsigned kOff_ItemLog_Related    = 0xF4;
    // The push itself, matched at the call's target before GroupItemLog reads
    // the queue: capacity at +0xC against count at +8, the grow step at +0x10,
    // tail at +4 taken modulo capacity, the array at +0x18, the slot zeroed
    // and count bumped. Grouping walks the ring by exactly these fields, so
    // when the push stops reading this way grouping stays off and the push
    // runs as before. +0xFAB0B0 on 1.0.0.3850.
    inline constexpr const char* kSig_ItemLogQueuePush =
        "48 89 5C 24 08 57 48 83 EC 20 48 8B D9 48 8B FA 8B 49 0C 39 4B 08 72 ?? 8B 43 10 85 C0 75 ?? "
        "48 8B 5C 24 30 48 83 C4 20 5F C3 8D 14 01 48 8B CB E8 ?? ?? ?? ?? 8B 43 04 33 D2 8D 48 01 F7 73 0C "
        "89 4B 04 48 8B 07 48 8B 4B 18 48 89 04 D1 B0 01 48 C7 07 00 00 00 00 FF 43 08";
    inline constexpr unsigned kOff_ItemLogQueue_Array = 0x18;

    // --- Event body layout --------------------------------------------------
    // Issue #32, build 2760: the inventory delete routine that
    // TrocTrDeleteItemFromInventoryOnceTimer's handler calls. Reached by
    // address for one verbose-log hook that says how the game answered a
    // delete, which is what turned 0x73353994 into eErrNoInvalidInventory.
    inline constexpr unsigned kRva_InvDelete   = 0x0FD169C0;
    // Its first 38 bytes, so the hook is only ever placed on this build.
    inline constexpr const char* kSig_InvDeletePrologue = "49 89 E3 49 89 5B 08 49 89 6B 10 49 89 73 18 49 89 7B 20 41 54 41 56 41 57 48 83 EC 70 4D 89 C7 49 89 D6 48 89 CD";
    inline constexpr unsigned kOff_Ev_One      = 0x30;
    inline constexpr unsigned kOff_Ev_Zero40   = 0x40;
    inline constexpr unsigned kOff_Ev_Zero48   = 0x48;
    inline constexpr unsigned kOff_Ev_Player   = 0x50;
    inline constexpr unsigned kOff_Ev_Route    = 0x58;
    inline constexpr unsigned kOff_Ev_Desc     = 0x60;
    inline constexpr unsigned kOff_Ev_Size     = 0x68;
    inline constexpr unsigned kOff_Ev_Buffer   = 0x70;
    inline constexpr unsigned kOff_Ev_Flag78   = 0x78;
    inline constexpr unsigned kOff_Desc_Size   = 0x18; // u16 payload size on the descriptor
}
