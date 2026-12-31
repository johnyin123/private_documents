{#-无盘CDROM-#}
<disk type='file' device='cdrom'>
  <driver name='qemu' type='raw'/>
  <target dev='{{ vm_last_disk }}' bus='{{ vm_disk_bus | default("sata", true) }}'/>
  <readonly/>
</disk>
